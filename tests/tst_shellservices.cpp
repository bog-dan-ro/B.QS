#include "decorations/BeDecoration.hpp"
#include "decorations/BeLook.hpp"
#include "shell/applications/ApplicationLauncher.hpp"
#include "shell/applications/ApplicationIcon.hpp"
#include "shell/applications/ApplicationRegistry.hpp"
#include "shell/applications/DesktopEntry.hpp"
#include "shell/applications/DesktopMenu.hpp"
#include "shell/MenuView.hpp"
#include "shell/Session.hpp"
#include "shell/Shell.hpp"
#include "shell/ShellWidget.hpp"
#include "shell/menu/LauncherDelegates.hpp"
#include "shell/menu/LauncherView.hpp"
#include "shell/deskbar/Deskbar.hpp"
#include "shell/audio/AudioBackend.hpp"
#include "shell/audio/AudioIcon.hpp"
#include "shell/audio/AudioService.hpp"
#include "shell/audio/AudioTypes.hpp"
#include "shell/audio/MockAudioBackend.hpp"
#include "shell/deskbar/AudioManagerView.hpp"
#include "shell/deskbar/DeskbarButton.hpp"
#include "shell/deskbar/RunningAppWidget.hpp"
#include "shell/deskbar/TrayLayout.hpp"
#include "shell/deskbar/TrayWidget.hpp"
#include "shell/deskbar/applets/AudioApplet.hpp"
#include "shell/deskbar/applets/ClockApplet.hpp"
#include "shell/deskbar/applets/DesktopNotificationApplet.hpp"
#include "shell/deskbar/applets/SystemMonitorApplet.hpp"
#include "shell/deskbar/NotificationManagerView.hpp"
#include "shell/notifications/NotificationIcon.hpp"
#include "shell/notifications/NotificationService.hpp"
#include "shell/notifications/NotificationTypes.hpp"
#include "shell/deskbar/status/StatusNotifierWidget.hpp"
#include "shell/statusnotifier/DBusMenuModel.hpp"
#include "shell/statusnotifier/StatusNotifierTypes.hpp"
#include "shell/statusnotifier/StatusNotifierItemProxy.hpp"
#include "shell/statusnotifier/StatusNotifierWatcher.hpp"
#include "compositor/SurfaceView.hpp"
#include "platform/CursorTheme.hpp"
#include "renderer/PixelConversion.hpp"
#include "settings/DeskbarSettings.hpp"
#include "shell/deskbar/RunningAppsArea.hpp"
#include "wm/ShellSurface.hpp"
#include "wm/Window.hpp"
#include "wm/WindowManager.hpp"

#include <csignal>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <vector>
#include <QCheckBox>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDBusVariant>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QListView>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QSlider>
#include <QStandardPaths>
#include <QStringListModel>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>
#include <QTextStream>
#include <QWaylandBufferRef>
#include <QToolButton>

using namespace bqs::shell;

namespace {

bool writeFile(const QString &fileName, const QString &contents)
{
    QFile file(fileName);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    QTextStream stream(&file);
    stream << contents;
    return stream.status() == QTextStream::Ok;
}

QString desktopEntry(const QString &name, const QString &extra = {})
{
    return QStringLiteral("[Desktop Entry]\nType=Application\nName=%1\nExec=/bin/true\n%2").arg(name, extra);
}

} // namespace

class FakeStatusItem final : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.StatusNotifierItem")
    Q_PROPERTY(QString Id READ id CONSTANT)
    Q_PROPERTY(QString Title READ title CONSTANT)
    Q_PROPERTY(QString Status READ status CONSTANT)
    Q_PROPERTY(QString Category READ category CONSTANT)
    Q_PROPERTY(QString IconName READ iconName CONSTANT)
    Q_PROPERTY(bqs::shell::StatusNotifierPixmapList IconPixmap READ iconPixmap CONSTANT)
    Q_PROPERTY(bqs::shell::StatusNotifierToolTip ToolTip READ toolTip CONSTANT)
    Q_PROPERTY(bool ItemIsMenu READ itemIsMenu CONSTANT)
    Q_PROPERTY(QDBusObjectPath Menu READ menu CONSTANT)

public:
    QString id() const { return QStringLiteral("bqs-test-item"); }
    QString title() const { return QStringLiteral("B.QS test item"); }
    QString status() const { return QStringLiteral("Active"); }
    QString category() const { return QStringLiteral("ApplicationStatus"); }
    QString iconName() const { return {}; }
    StatusNotifierPixmapList iconPixmap() const { return { { 1, 1, QByteArray::fromHex("ff102030") } }; }
    StatusNotifierToolTip toolTip() const
    {
        return { {},
                 { { 1, 1, QByteArray::fromHex("ff405060") } },
                 QStringLiteral("Test tooltip"),
                 QStringLiteral("<b>plain subtitle</b>") };
    }
    bool itemIsMenu() const { return false; }
    QDBusObjectPath menu() const { return QDBusObjectPath(QStringLiteral("/Menu")); }

public Q_SLOTS:
    Q_SCRIPTABLE void Activate(int x, int y) { emit activated(x, y); }
    Q_SCRIPTABLE void SecondaryActivate(int x, int y) { emit secondaryActivated(x, y); }
    Q_SCRIPTABLE void ContextMenu(int x, int y) { emit contextMenuRequested(x, y); }
    Q_SCRIPTABLE void Scroll(int delta, const QString &orientation) { emit scrolled(delta, orientation); }

Q_SIGNALS:
    void activated(int x, int y);
    void secondaryActivated(int x, int y);
    void contextMenuRequested(int x, int y);
    void scrolled(int delta, const QString &orientation);
};

class FakeDBusMenu final : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "com.canonical.dbusmenu")

public Q_SLOTS:
    Q_SCRIPTABLE void GetLayout(int parentId, int recursionDepth, const QStringList &propertyNames, uint &revision,
                                bqs::shell::DBusMenuLayout &layout)
    {
        Q_UNUSED(parentId);
        Q_UNUSED(recursionDepth);
        Q_UNUSED(propertyNames);
        revision = 1;
        layout.id = 0;
        layout.children = {
            { 7,
              { { QStringLiteral("label"), QStringLiteral("_Open") },
                { QStringLiteral("enabled"), true },
                { QStringLiteral("visible"), true } },
              {} },
            { 8, { { QStringLiteral("type"), QStringLiteral("separator") } }, {} },
        };
    }

    Q_SCRIPTABLE bool AboutToShow(int id)
    {
        emit aboutToShowCalled(id);
        return false;
    }

    Q_SCRIPTABLE void Event(int id, const QString &eventId, const QDBusVariant &data, uint timestamp)
    {
        Q_UNUSED(data);
        Q_UNUSED(timestamp);
        emit eventCalled(id, eventId);
    }

Q_SIGNALS:
    void aboutToShowCalled(int id);
    void eventCalled(int id, const QString &eventId);
};

class FakeShellSurface final : public bqs::wm::ShellSurface
{
    Q_OBJECT

public:
    QWaylandSurface *surface() const override { return nullptr; }
    ShellSurface *parentShellSurface() const override { return m_parentShellSurface; }
    QString title() const override { return m_title.isEmpty() ? QStringLiteral("Fake window") : m_title; }
    QString applicationId() const override { return m_applicationId; }
    qint64 processId() const override { return m_processId; }
    bool isMapped() const override { return m_mapped; }
    QRect windowGeometry() const override { return QRect(0, 0, 320, 200); }
    bool isModal() const override { return m_modal; }
    bool isDecorated() const override
    {
        if (m_roleUnavailable)
            ++m_readsAfterRoleGone;
        return m_decorated;
    }
    void configure(const QSize &size, bool, bool, bool, bool resizing) override
    {
        ++m_configureCount;
        m_configuredSize = size;
        m_configuredResizing = resizing;
    }
    void requestClose() override { emit closeRequested(); }

    void setTitle(const QString &title)
    {
        m_title = title;
        emit titleChanged();
    }

    void setApplicationId(const QString &applicationId)
    {
        m_applicationId = applicationId;
        emit applicationIdChanged();
    }

    void setMapped(bool mapped)
    {
        if (m_mapped == mapped)
            return;
        m_mapped = mapped;
        emit mappedChanged(mapped);
    }

    void setMappedSilently(bool mapped) { m_mapped = mapped; }
    void setProcessId(qint64 processId) { m_processId = processId; }

    void setParentShellSurface(ShellSurface *parent)
    {
        m_parentShellSurface = parent;
        emit parentSurfaceChanged();
    }

    void setModal(bool modal)
    {
        m_modal = modal;
        emit modalChanged();
    }

    void setDecorated(bool decorated)
    {
        m_decorated = decorated;
        emit decorationChanged();
    }

    void setDecoratedSilently(bool decorated) { m_decorated = decorated; }
    void markRoleUnavailable() { m_roleUnavailable = true; }
    int readsAfterRoleGone() const { return m_readsAfterRoleGone; }
    int configureCount() const { return m_configureCount; }
    QSize configuredSize() const { return m_configuredSize; }
    bool configuredResizing() const { return m_configuredResizing; }

    void requestMinimize() { emit minimizeRequested(); }
    void requestFullscreen(bool fullscreen) { emit fullscreenRequested(fullscreen); }
    void closeRole() { emit closed(); }

Q_SIGNALS:
    void closeRequested();

private:
    QString m_title;
    QString m_applicationId = QStringLiteral("org.example.Fake");
    ShellSurface *m_parentShellSurface = nullptr;
    bool m_mapped = true;
    bool m_modal = false;
    bool m_decorated = true;
    bool m_roleUnavailable = false;
    mutable int m_readsAfterRoleGone = 0;
    int m_configureCount = 0;
    QSize m_configuredSize;
    bool m_configuredResizing = false;
    qint64 m_processId = 0;
};

class ShellServicesTest final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void cleanupTestCase();
    void applicationDiscovery();
    void concurrentLocalizedDiscovery();
    void execExpansion();
    void launchRecords();
    void statusPixmapByteOrder();
    void watcherLifecycle();
    void deskbarHierarchy();
    void runningApplicationMenuActions();
    void runningApplicationMenuLifecycle();
    void runningApplicationMenuOverflow();
    void deskbarPins();
    void launcherPinsAndSavedPins();
    void shellLayerDamage();
    void launcherHoverDamage();
    void menuIcons();
    void cursorSpritesFollowQtShapes();
    void applicationIcons();
    void iconThemeSelection();
    void trayKnobbles();
    void windowMappingLifecycle();
    void shorteningTitleDamagesOldTab();
    void windowUnmapDamagesPaintedDecoration();
    void windowRemovalAfterRoleDestruction();
    void largeInteractiveResizeConfigures();
    void surfaceViewAccumulatesCommitDamage();
    void surfaceViewViewportScale();
    void rgba8888ConversionMatchesQt();
    void minimizedWindowLifecycle();
    void modalDialogStacking();
    void undecoratedWindowLifecycle();
    void desktopEntrySpecCompliance();
    void localDesktopOverride();
    void desktopMenuSpec();
    void dynamicMenuViewCategories();
    void toolbarDragFollowsCursor();
    void launcherScrollbarInteraction();
    void trayLayoutAnchoring();
    void deskbarKnobbleResize();
    void systemMonitorMetricsParsing();
    void systemMonitorVisualRendering();
    void systemMonitorOptionsMenuAndDetailedToolTip();
    void appletFullscreenPauseResume();
    void windowManagerFullscreenSignal();
    void audioBackendAndService();
    void audioIconRendering();
    void audioAppletWheelMuteAndTray();
    void audioManagerViewInteraction();
    void audioAppletFullscreenPause();
    void popupMenuAlignmentAndSizing();
    void notificationServiceAndSpec();
    void notificationIconRendering();
    void notificationAppletAnimationAndTray();
    void notificationManagerViewInteraction();
    void notificationDeskbarAndShellIntegration();

private:
    std::unique_ptr<QTemporaryDir> m_tempSettingsDir;
};

void ShellServicesTest::initTestCase()
{
    m_tempSettingsDir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_tempSettingsDir->isValid());
    qputenv("BQS_SETTINGS_FILE", m_tempSettingsDir->filePath(QStringLiteral("test_settings.ini")).toUtf8());
    // Never the user's pins: they would add Deskbar rows, and a test that pins would save over them.
    qputenv("BQS_DESKBAR_SETTINGS_FILE", m_tempSettingsDir->filePath(QStringLiteral("deskbar.ini")).toUtf8());
    // What main() does, before the first widget exists.
    ShellWidget::disableBackingStoreBlits();
}

void ShellServicesTest::cleanupTestCase()
{
    qunsetenv("BQS_SETTINGS_FILE");
    qunsetenv("BQS_DESKBAR_SETTINGS_FILE");
}

void ShellServicesTest::applicationDiscovery()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString user = temporary.filePath(QStringLiteral("user/applications"));
    const QString system = temporary.filePath(QStringLiteral("system/applications"));
    QVERIFY(QDir().mkpath(user + QStringLiteral("/nested")));
    QVERIFY(QDir().mkpath(system));

    QVERIFY(writeFile(system + QStringLiteral("/overridden.desktop"), desktopEntry(QStringLiteral("System copy"))));
    QVERIFY(writeFile(user + QStringLiteral("/overridden.desktop"), desktopEntry(QStringLiteral("User copy"))));
    QVERIFY(writeFile(system + QStringLiteral("/hidden.desktop"), desktopEntry(QStringLiteral("Must stay hidden"))));
    QVERIFY(writeFile(user + QStringLiteral("/hidden.desktop"),
                      QStringLiteral("[Desktop Entry]\nType=Application\nHidden=true\n")));
    QVERIFY(writeFile(user + QStringLiteral("/nested/tool.desktop"),
                      desktopEntry(QStringLiteral("Tool"),
                                   QStringLiteral("Name[ro]=Unealtă\nCategories=Utility;Development;\n"))));
    QVERIFY(writeFile(user + QStringLiteral("/internal.desktop"),
                      desktopEntry(QStringLiteral("Internal"), QStringLiteral("NoDisplay=true\n"))));
    QVERIFY(writeFile(user + QStringLiteral("/other.desktop"),
                      desktopEntry(QStringLiteral("Other"), QStringLiteral("OnlyShowIn=OTHER;\n"))));
    QVERIFY(writeFile(user + QStringLiteral("/missing.desktop"),
                      desktopEntry(QStringLiteral("Missing"), QStringLiteral("TryExec=bqs-no-such-program\n"))));

    const QLocale previousLocale;
    QLocale::setDefault(QLocale(QStringLiteral("ro_RO")));
    ApplicationRegistry registry({ user, system }, { QStringLiteral("BQS") });
    QLocale::setDefault(previousLocale);
    QCOMPARE(registry.applications().size(), 3);
    QCOMPARE(registry.visibleApplications().size(), 2);
    QVERIFY(!registry.findById(QStringLiteral("hidden.desktop")));
    QVERIFY(!registry.findById(QStringLiteral("other.desktop")));
    QVERIFY(!registry.findById(QStringLiteral("missing.desktop")));
    QCOMPARE(registry.findById(QStringLiteral("overridden.desktop"))->name, QStringLiteral("User copy"));
    QCOMPARE(registry.findById(QStringLiteral("nested-tool.desktop"))->categories,
             QStringList({ QStringLiteral("Utility"), QStringLiteral("Development") }));
    QCOMPARE(registry.findById(QStringLiteral("nested-tool.desktop"))->name, QStringLiteral("Unealtă"));
    QVERIFY(registry.findById(QStringLiteral("internal.desktop"))->noDisplay);

    QSignalSpy changed(&registry, &ApplicationRegistry::applicationsChanged);
    QVERIFY(writeFile(user + QStringLiteral("/added.desktop"), desktopEntry(QStringLiteral("Added later"))));
    QTRY_VERIFY_WITH_TIMEOUT(registry.findById(QStringLiteral("added.desktop")), 3000);
    QVERIFY(!changed.isEmpty());
}

void ShellServicesTest::concurrentLocalizedDiscovery()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString applications = temporary.filePath(QStringLiteral("applications"));
    QVERIFY(QDir().mkpath(applications));

    constexpr int applicationCount = 384;
    for (int index = 0; index < applicationCount; ++index) {
        const QString contents = desktopEntry(
                QStringLiteral("Application %1").arg(index),
                QStringLiteral("Name[ro]=Aplicația %1\nGenericName[ro]=Instrument %1\nComment[ro]=Comentariu %1\n")
                        .arg(index));
        QVERIFY(writeFile(applications + QStringLiteral("/application-%1.desktop").arg(index), contents));
    }

    const QLocale previousLocale;
    QLocale::setDefault(QLocale(QStringLiteral("ro_RO")));
    ApplicationRegistry registry({ applications }, { QStringLiteral("BQS") });
    QLocale::setDefault(previousLocale);

    QCOMPARE(registry.applications().size(), applicationCount);
    for (const ApplicationEntry &application : registry.applications()) {
        QVERIFY(application.name.startsWith(QStringLiteral("Aplicația ")));
        QVERIFY(application.genericName.startsWith(QStringLiteral("Instrument ")));
        QVERIFY(application.comment.startsWith(QStringLiteral("Comentariu ")));
    }
}

void ShellServicesTest::execExpansion()
{
    ApplicationEntry application;
    application.id = QStringLiteral("viewer.desktop");
    application.desktopFile = QStringLiteral("/tmp/viewer.desktop");
    application.name = QStringLiteral("Image Viewer");
    application.icon = QStringLiteral("viewer-icon");
    application.exec = QStringLiteral("viewer --title \"%c\" %i %F %%");

    const QList<QUrl> urls{ QUrl::fromLocalFile(QStringLiteral("/tmp/a file.png")),
                            QUrl(QStringLiteral("https://example.invalid/image.png")) };
    const auto command = ApplicationLauncher::commandFor(application, urls);
    QVERIFY(command);
    QCOMPARE(command->program, QStringLiteral("viewer"));
    QCOMPARE(command->arguments,
             QStringList({ QStringLiteral("--title"), QStringLiteral("Image Viewer"), QStringLiteral("--icon"),
                           QStringLiteral("viewer-icon"), QStringLiteral("/tmp/a file.png"), QStringLiteral("%") }));

    application.exec = QStringLiteral("viewer %Z");
    QVERIFY(!ApplicationLauncher::commandFor(application));
    application.exec = QStringLiteral("viewer \"unterminated");
    QVERIFY(!ApplicationLauncher::commandFor(application));
}

// B.Secret's single sign-on: the launcher records, by pidfd inode, the program it started from a system entry
// with no file or URL and no terminal; the record ends with the process.
void ShellServicesTest::launchRecords()
{
    QTemporaryDir system, user;
    QVERIFY(system.isValid() && user.isValid());
    ApplicationLauncher launcher;
    launcher.setSystemApplications(system.path());
    const QString shell = QFileInfo(QStandardPaths::findExecutable(QStringLiteral("sh"))).canonicalFilePath();
    QVERIFY(!shell.isEmpty());

    // Starts an entry whose program writes its pid, then waits; returns that pid and its pidfd inode.
    int serial = 0;
    const auto start = [&](const QString &directory, const QList<QUrl> &urls) {
        const QString pidFile = user.filePath(QStringLiteral("pid%1").arg(++serial));
        ApplicationEntry entry;
        entry.id = QStringLiteral("probe%1.desktop").arg(serial);
        entry.desktopFile = directory + QLatin1Char('/') + entry.id;
        QFile file(entry.desktopFile);
        if (!file.open(QIODevice::WriteOnly))
            return std::pair<pid_t, quint64>{ 0, 0 };
        file.close();
        entry.exec = QStringLiteral("sh -c \"echo \\$\\$ > %1; exec sleep 30\" %u").arg(pidFile);
        launcher.launch(entry, urls);
        QFile pid(pidFile);
        if (!QTest::qWaitFor([&] { return pid.exists() && pid.size() > 0; }, 5000) || !pid.open(QIODevice::ReadOnly))
            return std::pair<pid_t, quint64>{ 0, 0 };
        const pid_t p = pid.readAll().trimmed().toInt();
        const int fd = int(syscall(SYS_pidfd_open, p, 0));
        struct stat st{};
        const bool ok = fd >= 0 && fstat(fd, &st) == 0;
        if (fd >= 0)
            ::close(fd);
        return std::pair<pid_t, quint64>{ p, ok ? quint64(st.st_ino) : 0 };
    };

    const auto [systemPid, systemInode] = start(system.path(), {});
    QVERIFY(systemPid > 0 && systemInode != 0);
    QCOMPARE(launcher.launchedProgram(systemInode), shell); // what was exec'd, canonical (sh -> dash)

    const auto [userPid, userInode] = start(user.path(), {});
    QVERIFY(userPid > 0 && userInode != 0);
    QVERIFY(launcher.launchedProgram(userInode).isEmpty()); // not a system entry

    const auto [urlPid, urlInode] = start(system.path(), { QUrl::fromLocalFile(user.filePath(QStringLiteral("doc"))) });
    QVERIFY(urlPid > 0 && urlInode != 0);
    QVERIFY(launcher.launchedProgram(urlInode).isEmpty()); // a file from elsewhere

    for (const pid_t p : { userPid, urlPid })
        kill(p, SIGTERM);
    kill(systemPid, SIGTERM);
    QTRY_VERIFY_WITH_TIMEOUT(launcher.launchedProgram(systemInode).isEmpty(), 5000); // gone with the process
}

void ShellServicesTest::statusPixmapByteOrder()
{
    StatusNotifierPixmap pixel;
    pixel.width = 1;
    pixel.height = 1;
    pixel.data = QByteArray::fromHex("80402010"); // A, R, G, B in D-Bus/network byte order.
    const QImage image = statusNotifierImage(pixel);
    QCOMPARE(image.size(), QSize(1, 1));
    QCOMPARE(qAlpha(image.pixel(0, 0)), 0x80);
    QCOMPARE(qRed(image.pixel(0, 0)), 0x40);
    QCOMPARE(qGreen(image.pixel(0, 0)), 0x20);
    QCOMPARE(qBlue(image.pixel(0, 0)), 0x10);

    StatusNotifierPixmap small{ 16, 16, QByteArray(16 * 16 * 4, '\0') };
    StatusNotifierPixmap large{ 32, 32, QByteArray(32 * 32 * 4, '\0') };
    QCOMPARE(bestStatusNotifierImage({ small, large }, QSize(24, 24)).size(), QSize(16, 16));
}

void ShellServicesTest::watcherLifecycle()
{
    StatusNotifierWatcher watcher;
    QVERIFY(watcher.isAvailable());
    QDBusConnection bus = QDBusConnection::sessionBus();

    const QString itemService = QStringLiteral("org.example.BqsTestItem");
    QVERIFY(bus.registerService(itemService));
    FakeStatusItem fakeItem;
    FakeDBusMenu fakeMenu;
    QVERIFY(bus.registerObject(QStringLiteral("/StatusNotifierItem"), &fakeItem,
                               QDBusConnection::ExportAllProperties | QDBusConnection::ExportAllSlots));
    QVERIFY(bus.registerObject(QStringLiteral("/Menu"), &fakeMenu, QDBusConnection::ExportAllSlots));
    QSignalSpy registered(&watcher, &StatusNotifierWatcher::StatusNotifierItemRegistered);
    QDBusInterface watcherInterface(QStringLiteral("org.kde.StatusNotifierWatcher"),
                                    QStringLiteral("/StatusNotifierWatcher"),
                                    QStringLiteral("org.kde.StatusNotifierWatcher"), bus);
    QVERIFY(watcherInterface.isValid());
    const QDBusReply<void> registration =
            watcherInterface.call(QStringLiteral("RegisterStatusNotifierItem"), itemService);
    QVERIFY2(registration.isValid(), qPrintable(registration.error().message()));
    QCOMPARE(registered.count(), 1);

    StatusNotifierItemProxy proxy({ itemService, QDBusObjectPath(QStringLiteral("/StatusNotifierItem")) });
    QSignalSpy ready(&proxy, &StatusNotifierItemProxy::readyChanged);
    QTRY_COMPARE(ready.count(), 1);
    QCOMPARE(proxy.id(), QStringLiteral("bqs-test-item"));
    QCOMPARE(proxy.title(), QStringLiteral("B.QS test item"));
    QCOMPARE(proxy.processId(), QCoreApplication::applicationPid());
    QVERIFY(!proxy.icon().isNull());
    QVERIFY(!proxy.toolTipIcon().isNull());
    QCOMPARE(proxy.toolTipTitle(), QStringLiteral("Test tooltip"));
    QCOMPARE(proxy.toolTipSubTitle(), QStringLiteral("plain subtitle"));
    DBusMenuModel *menu = proxy.menuModel();
    QVERIFY(menu);
    QSignalSpy menuChanged(menu, &DBusMenuModel::layoutChanged);
    QTRY_VERIFY(!menuChanged.isEmpty());
    QCOMPARE(menu->actions().size(), 2);
    QCOMPARE(menu->actions().first().id, 7);
    QCOMPARE(menu->actions().first().label, QStringLiteral("Open"));
    QCOMPARE(watcher.registeredStatusNotifierItems(), QStringList(itemService + QStringLiteral("/StatusNotifierItem")));
    watcherInterface.call(QDBus::NoBlock, QStringLiteral("RegisterStatusNotifierItem"), itemService);
    QTest::qWait(25);
    QCOMPARE(registered.count(), 1);

    QSignalSpy activated(&fakeItem, &FakeStatusItem::activated);
    QSignalSpy secondaryActivated(&fakeItem, &FakeStatusItem::secondaryActivated);
    QSignalSpy contextMenuRequested(&fakeItem, &FakeStatusItem::contextMenuRequested);
    QSignalSpy scrolled(&fakeItem, &FakeStatusItem::scrolled);
    proxy.activate(QPoint(11, 12));
    proxy.secondaryActivate(QPoint(13, 14));
    proxy.contextMenu(QPoint(15, 16));
    proxy.scroll(120, Qt::Vertical);
    QTRY_COMPARE(activated.count(), 1);
    QTRY_COMPARE(secondaryActivated.count(), 1);
    QTRY_COMPARE(contextMenuRequested.count(), 1);
    QTRY_COMPARE(scrolled.count(), 1);
    QCOMPARE(activated.first(), QVariantList({ 11, 12 }));
    QCOMPARE(scrolled.first(), QVariantList({ 120, QStringLiteral("vertical") }));

    StatusNotifierWidget statusWidget(&proxy);
    statusWidget.resize(statusWidget.sizeHint());
    QSignalSpy itemActivated(&statusWidget, &StatusNotifierWidget::activated);
    QTest::mouseClick(&statusWidget, Qt::LeftButton, Qt::NoModifier, QPoint(10, 10));
    QCOMPARE(itemActivated.count(), 1);
    QTRY_COMPARE(activated.count(), 2);

    QSignalSpy aboutToShow(&fakeMenu, &FakeDBusMenu::aboutToShowCalled);
    QSignalSpy menuEvent(&fakeMenu, &FakeDBusMenu::eventCalled);
    menu->aboutToShow();
    menu->trigger(7);
    QTRY_COMPARE(aboutToShow.count(), 1);
    QTRY_COMPARE(menuEvent.count(), 1);
    QCOMPARE(menuEvent.first(), QVariantList({ 7, QStringLiteral("clicked") }));

    bus.unregisterObject(QStringLiteral("/StatusNotifierItem"));
    bus.unregisterObject(QStringLiteral("/Menu"));
    QVERIFY(bus.unregisterService(itemService));
    QTRY_VERIFY(watcher.registeredStatusNotifierItems().isEmpty());

    const QString hostService = QStringLiteral("org.example.BqsTestHost");
    QVERIFY(bus.registerService(hostService));
    watcher.RegisterStatusNotifierHost(hostService);
    QVERIFY(watcher.isStatusNotifierHostRegistered());
    QVERIFY(bus.unregisterService(hostService));
    QTRY_VERIFY(!watcher.isStatusNotifierHostRegistered());
}

void ShellServicesTest::deskbarHierarchy()
{
    Deskbar deskbar(nullptr);
    deskbar.resize(136, 600);
    deskbar.setApplications({ { QStringLiteral("org.example.One"), QStringLiteral("One"), {}, 1, true },
                              { QStringLiteral("org.example.Two"), QStringLiteral("Two"), {}, 2, false } });
    const QList<RunningAppWidget *> appWidgets = deskbar.findChildren<RunningAppWidget *>();
    QCOMPARE(appWidgets.size(), 2);
    RunningAppWidget *groupedWidget = nullptr;
    for (RunningAppWidget *widget : appWidgets) {
        if (widget->applicationId() == QLatin1String("org.example.Two"))
            groupedWidget = widget;
    }
    QVERIFY(groupedWidget);
    QCOMPARE(groupedWidget->groupCount(), 2);
    DeskbarButton *startButton = deskbar.findChild<DeskbarButton *>(QStringLiteral("deskbarStartButton"));
    QVERIFY(startButton);
    QCOMPARE(startButton->role(), DeskbarButton::Role::Header);
    // Deskbar now stays shown offscreen; newly added rows receive their
    // show/layout events on the event loop before the compositor paints.
    QCoreApplication::processEvents();
    const QImage image = deskbar.backingImage(1.0);
    QVERIFY(!image.isNull());
    QCOMPARE(image.size(), deskbar.size());
    QCOMPARE(image.pixelColor(50, 45), bqs::look::selectionTop());
    QCOMPARE(image.pixelColor(50, 66), bqs::look::selectionEdge());
    QCOMPARE(image.pixelColor(50, 67), bqs::look::deskbarRowTop());
    QCOMPARE(image.pixelColor(50, 88), bqs::look::deskbarRowSeparator());
    const quint64 populatedRevision = deskbar.revision();

    deskbar.setApplications({ { QStringLiteral("org.example.One"), QStringLiteral("One"), {}, 1, false },
                              { QStringLiteral("org.example.Two"), QStringLiteral("Two"), {}, 2, true } });
    const QImage switchedImage = deskbar.backingImage(1.0);
    QCOMPARE(switchedImage.pixelColor(50, 45), bqs::look::deskbarRowTop());
    QCOMPARE(switchedImage.pixelColor(50, 67), bqs::look::selectionTop());

    deskbar.setApplications({});
    QCoreApplication::processEvents();
    QCOMPARE(deskbar.findChildren<RunningAppWidget *>().size(), 0);
    QCOMPARE(deskbar.size(), QSize(136, 600));
    const QImage emptyImage = deskbar.backingImage(1.0);
    QVERIFY(deskbar.revision() > populatedRevision);
    QVERIFY(emptyImage != image);
}

namespace {

MenuView *visibleMenu(const Shell &shell)
{
    for (const Shell::Layer &layer : shell.layers()) {
        if (auto *menu = qobject_cast<MenuView *>(layer.widget))
            return menu;
    }
    return nullptr;
}

bool openRunningMenu(Shell &shell, const QString &applicationId)
{
    QCoreApplication::processEvents();
    const auto widgets = shell.deskbar()->findChildren<RunningAppWidget *>();
    for (RunningAppWidget *widget : widgets) {
        if (widget->applicationId() != applicationId)
            continue;
        const QPoint position = shell.layers().first().geometry.topLeft()
                                + widget->mapTo(shell.deskbar(), widget->rect().center());
        if (!shell.handlePointerPress(position, Qt::RightButton) || visibleMenu(shell))
            return false;
        return shell.handlePointerRelease(position, Qt::RightButton) && visibleMenu(shell);
    }
    return false;
}

QModelIndex runningMenuItem(const Shell &shell, const QString &label)
{
    MenuView *menu = visibleMenu(shell);
    auto *list = menu ? menu->findChild<QListView *>(QStringLiteral("popupList")) : nullptr;
    if (!list)
        return {};
    for (int row = 0; row < list->model()->rowCount(); ++row) {
        const QModelIndex index = list->model()->index(row, 0);
        if (index.data().toString() == label)
            return index;
    }
    return {};
}

bool selectRunningMenuItem(Shell &shell, const QString &label)
{
    const QModelIndex index = runningMenuItem(shell, label);
    if (!index.isValid() || !(index.flags() & Qt::ItemIsEnabled))
        return false;
    auto *list = visibleMenu(shell)->findChild<QListView *>(QStringLiteral("popupList"));
    QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    for (int step = 0; step < list->model()->rowCount(); ++step) {
        if (list->currentIndex() == index) {
            QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            return shell.handleKeyPress(&enter) && !visibleMenu(shell);
        }
        shell.handleKeyPress(&down);
    }
    return false;
}

bool clickRunningMenuItem(Shell &shell, const QString &label)
{
    MenuView *menu = visibleMenu(shell);
    if (!menu)
        return false;
    // Let pending work rebuild the popup model first: a QModelIndex taken
    // before processEvents() can point into a model that no longer exists.
    QCoreApplication::processEvents();
    menu->backingImage(1.0);
    const QModelIndex index = runningMenuItem(shell, label);
    if (!index.isValid() || !(index.flags() & Qt::ItemIsEnabled))
        return false;
    auto *list = menu->findChild<QListView *>(QStringLiteral("popupList"));
    list->scrollTo(index);
    for (const Shell::Layer &layer : shell.layers()) {
        if (layer.widget == menu) {
            const QPoint position = layer.geometry.topLeft()
                                    + list->viewport()->mapTo(menu, list->visualRect(index).center());
            return shell.handlePointerPress(position, Qt::LeftButton)
                   && shell.handlePointerRelease(position, Qt::LeftButton) && !visibleMenu(shell);
        }
    }
    return false;
}

//! A pins file of the test's own for as long as it lives, so pins never reach the next test.
class ScopedPinsFile
{
public:
    ScopedPinsFile() : m_previous(qgetenv("BQS_DESKBAR_SETTINGS_FILE"))
    {
        qputenv("BQS_DESKBAR_SETTINGS_FILE", path().toUtf8());
    }
    ~ScopedPinsFile() { qputenv("BQS_DESKBAR_SETTINGS_FILE", m_previous); }
    QString path() const { return m_directory.filePath(QStringLiteral("deskbar.ini")); }

private:
    QTemporaryDir m_directory;
    QByteArray m_previous;
};

//! The Deskbar's application rows, top to bottom.
QList<RunningAppWidget *> deskbarRows(const Shell &shell)
{
    QCoreApplication::processEvents();
    QList<RunningAppWidget *> rows;
    auto *area = shell.deskbar()->findChild<RunningAppsArea *>();
    for (int index = 0; area && index < area->layout()->count(); ++index) {
        if (auto *row = qobject_cast<RunningAppWidget *>(area->layout()->itemAt(index)->widget()))
            rows.append(row);
    }
    return rows;
}

QStringList deskbarRowIds(const Shell &shell)
{
    QStringList ids;
    for (RunningAppWidget *row : deskbarRows(shell))
        ids.append(row->applicationId());
    return ids;
}

RunningAppWidget *deskbarRow(const Shell &shell, const QString &applicationId)
{
    for (RunningAppWidget *row : deskbarRows(shell)) {
        if (row->applicationId() == applicationId)
            return row;
    }
    return nullptr;
}

QPoint deskbarPosition(const Shell &shell, QWidget *widget)
{
    return shell.layers().first().geometry.topLeft() + widget->mapTo(shell.deskbar(), widget->rect().center());
}

bool clickDeskbar(Shell &shell, QWidget *widget)
{
    const QPoint position = deskbarPosition(shell, widget);
    return shell.handlePointerPress(position, Qt::LeftButton) && shell.handlePointerRelease(position, Qt::LeftButton);
}

void typeIntoShell(Shell &shell, const QString &text)
{
    for (const QChar character : text) {
        QKeyEvent key(QEvent::KeyPress, Qt::Key_unknown, Qt::NoModifier, QString(character));
        shell.handleKeyPress(&key);
    }
}

//! The launcher's row for \a label, after a search; and where it is on the desktop.
QModelIndex launcherItem(const Shell &shell, const QString &label, QPoint *position)
{
    MenuView *menu = visibleMenu(shell);
    if (!menu || menu->mode() != MenuView::Mode::Launcher)
        return {};
    menu->backingImage(1.0);
    auto *apps = menu->findChild<QListView *>(QStringLiteral("appView"));
    for (int row = 0; apps && row < apps->model()->rowCount(); ++row) {
        const QModelIndex index = apps->model()->index(row, 0);
        if (index.data().toString() != label)
            continue;
        for (const Shell::Layer &layer : shell.layers()) {
            if (layer.widget == menu)
                *position = layer.geometry.topLeft() + apps->viewport()->mapTo(menu, apps->visualRect(index).center());
        }
        return index;
    }
    return {};
}

} // namespace

void ShellServicesTest::runningApplicationMenuActions()
{
    bqs::deco::Decoration decoration(QApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    manager.setOutputSize(QSize(800, 600));
    Shell shell(&manager, QStringLiteral("wayland-bqs-test"));
    shell.setOutputSize(QSize(800, 600));

    auto *firstSurface = new FakeShellSurface;
    firstSurface->setTitle(QStringLiteral("First document"));
    auto *secondSurface = new FakeShellSurface;
    secondSurface->setTitle(QStringLiteral("Second document"));
    auto *otherSurface = new FakeShellSurface;
    otherSurface->setApplicationId(QStringLiteral("org.example.Other"));
    bqs::wm::Window *first = manager.addWindow(firstSurface);
    bqs::wm::Window *second = manager.addWindow(secondSurface);
    bqs::wm::Window *other = manager.addWindow(otherSurface);
    manager.setMinimized(second, true);
    const QString appId = first->applicationId();

    QVERIFY(openRunningMenu(shell, appId));
    QCOMPARE(manager.activeWindow(), other); // Opening the menu preserves focus and visibility.
    QVERIFY(!first->isMinimized());
    QVERIFY(second->isMinimized());
    QVERIFY(runningMenuItem(shell, QStringLiteral("Hide First document")).isValid());
    QVERIFY(runningMenuItem(shell, QStringLiteral("Show Second document")).isValid());
    QVERIFY(clickRunningMenuItem(shell, QStringLiteral("Hide First document")));
    QVERIFY(first->isMinimized());
    QVERIFY(second->isMinimized());
    QVERIFY(!other->isMinimized());
    QCOMPARE(shell.deskbar()->findChildren<RunningAppWidget *>().size(), 2);

    QVERIFY(openRunningMenu(shell, appId));
    QVERIFY(!(runningMenuItem(shell, QStringLiteral("Hide all windows")).flags() & Qt::ItemIsEnabled));
    QVERIFY(selectRunningMenuItem(shell, QStringLiteral("Show Second document")));
    QVERIFY(first->isMinimized());
    QVERIFY(!second->isMinimized());
    QCOMPARE(manager.activeWindow(), second);

    QVERIFY(openRunningMenu(shell, appId));
    QVERIFY(clickRunningMenuItem(shell, QStringLiteral("Show all windows")));
    QVERIFY(!first->isMinimized());
    QVERIFY(!second->isMinimized());

    QVERIFY(openRunningMenu(shell, appId));
    QVERIFY(!(runningMenuItem(shell, QStringLiteral("Show all windows")).flags() & Qt::ItemIsEnabled));
    QVERIFY(selectRunningMenuItem(shell, QStringLiteral("Hide all windows")));
    QVERIFY(first->isMinimized());
    QVERIFY(second->isMinimized());
    QVERIFY(!other->isMinimized());

    // Close requests also reach hidden windows, and stay inside this app group.
    QSignalSpy firstClosed(firstSurface, &FakeShellSurface::closeRequested);
    QSignalSpy secondClosed(secondSurface, &FakeShellSurface::closeRequested);
    QSignalSpy otherClosed(otherSurface, &FakeShellSurface::closeRequested);
    QVERIFY(openRunningMenu(shell, appId));
    QVERIFY(clickRunningMenuItem(shell, QStringLiteral("Close app")));
    QCOMPARE(firstClosed.size(), 1);
    QCOMPARE(secondClosed.size(), 1);
    QCOMPARE(otherClosed.size(), 0);
    QCOMPARE(manager.windowsInCreationOrder().size(), 3); // The client may decline to close.
}

void ShellServicesTest::runningApplicationMenuLifecycle()
{
    bqs::deco::Decoration decoration(QApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    manager.setOutputSize(QSize(800, 600));
    Shell shell(&manager, QStringLiteral("wayland-bqs-test"));
    shell.setOutputSize(QSize(800, 600));
    auto *firstSurface = new FakeShellSurface;
    firstSurface->setTitle(QStringLiteral("Original"));
    bqs::wm::Window *first = manager.addWindow(firstSurface);
    const QString appId = first->applicationId();

    QKeyEvent contextKey(QEvent::KeyPress, Qt::Key_F10, Qt::ShiftModifier);
    QVERIFY(!shell.handleKeyPress(&contextKey)); // Client context-menu shortcuts pass through.
    QCoreApplication::processEvents();
    RunningAppWidget *widget = shell.deskbar()->findChild<RunningAppWidget *>();
    QVERIFY(widget);
    const QPoint position = shell.layers().first().geometry.topLeft()
                            + widget->mapTo(shell.deskbar(), widget->rect().center());
    QVERIFY(shell.handlePointerPress(position, Qt::LeftButton));
    QVERIFY(shell.handlePointerRelease(position, Qt::LeftButton));
    manager.activate(first);
    QVERIFY(shell.handleKeyPress(&contextKey));
    QVERIFY(visibleMenu(shell));
    firstSurface->setTitle(QStringLiteral("Renamed"));
    QCOMPARE(visibleMenu(shell)->mode(), MenuView::Mode::Popup);
    QVERIFY(runningMenuItem(shell, QStringLiteral("Hide Renamed")).isValid());
    QVERIFY(!runningMenuItem(shell, QStringLiteral("Hide Original")).isValid());
    shell.setOutputSize(QSize(700, 500));
    QVERIFY(runningMenuItem(shell, QStringLiteral("Hide Renamed")).isValid());

    auto *secondSurface = new FakeShellSurface;
    secondSurface->setTitle(QStringLiteral("New window"));
    bqs::wm::Window *second = manager.addWindow(secondSurface);
    QVERIFY(runningMenuItem(shell, QStringLiteral("Hide New window")).isValid());
    manager.setMinimized(first, true);
    QVERIFY(runningMenuItem(shell, QStringLiteral("Show Renamed")).isValid());
    manager.removeWindow(first);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(!runningMenuItem(shell, QStringLiteral("Show Renamed")).isValid());
    QVERIFY(selectRunningMenuItem(shell, QStringLiteral("Hide New window")));
    QVERIFY(second->isMinimized());

    QVERIFY(openRunningMenu(shell, appId));
    manager.removeWindow(second);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(!visibleMenu(shell));

    auto *replacement = manager.addWindow(new FakeShellSurface);
    QVERIFY(openRunningMenu(shell, appId));
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QVERIFY(shell.handleKeyPress(&escape));
    QVERIFY(!visibleMenu(shell));
    QVERIFY(!replacement->isMinimized());
    QVERIFY(openRunningMenu(shell, appId));
    QVERIFY(shell.handlePointerPress(QPoint(10, 400), Qt::LeftButton));
    QVERIFY(!visibleMenu(shell));
    QVERIFY(!replacement->isMinimized());
}

void ShellServicesTest::runningApplicationMenuOverflow()
{
    bqs::deco::Decoration decoration(QApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    const QSize output(640, 480);
    manager.setOutputSize(output);
    Shell shell(&manager, QStringLiteral("wayland-bqs-test"));
    shell.setOutputSize(output);
    QList<bqs::wm::Window *> windows;
    for (int index = 0; index < 30; ++index) {
        auto *surface = new FakeShellSurface;
        surface->setTitle(QStringLiteral("Document %1").arg(index));
        windows.append(manager.addWindow(surface));
    }
    QVERIFY(openRunningMenu(shell, windows.first()->applicationId()));
    MenuView *menu = visibleMenu(shell);
    QVERIFY(menu);
    QCoreApplication::processEvents();
    menu->backingImage(1.0);
    QRect geometry;
    for (const Shell::Layer &layer : shell.layers()) {
        if (layer.widget == menu)
            geometry = layer.geometry;
    }
    QVERIFY(QRect(QPoint(), output).contains(geometry));
    auto *list = menu->findChild<QListView *>(QStringLiteral("popupList"));
    QVERIFY(list);
    QVERIFY(list->verticalScrollBar()->maximum() > 0);
    QVERIFY(shell.handlePointerMove(geometry.center()));
    QVERIFY(shell.handleMouseWheel(QPoint(0, -120)));
    QVERIFY(list->verticalScrollBar()->value() > 0);
    QVERIFY(selectRunningMenuItem(shell, QStringLiteral("Hide all windows")));
    for (bqs::wm::Window *window : windows)
        QVERIFY(window->isMinimized());
}

namespace {

class OpaqueLayer final : public ShellWidget
{
protected:
    void paintEvent(QPaintEvent *event) override
    {
        QPainter painter(this);
        painter.fillRect(event->rect(), QColor(40, 90, 150));
    }
};

//! The layer rendered whole, the way backingImage() rendered it before it tracked damage.
QImage wholeLayer(ShellWidget &layer)
{
    QImage image(layer.size(), QImage::Format_RGBA8888_Premultiplied);
    image.fill(Qt::transparent);
    layer.render(&image, QPoint(), QRegion(), QWidget::DrawChildren);
    return image;
}

} // namespace

/*
 * An application pinned to the Deskbar keeps its row, at the top, whether or
 * not it is running; a click on a row with no windows starts it.
 */
void ShellServicesTest::deskbarPins()
{
    const ScopedPinsFile file;
    const QString pins = file.path();
    bqs::deco::Decoration decoration(QApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    manager.setOutputSize(QSize(800, 600));
    Shell shell(&manager, QStringLiteral("wayland-bqs-test"));
    shell.setOutputSize(QSize(800, 600));
    const QString desktop = QStringLiteral("bqs-desktop-settings");
    const QString other = QStringLiteral("org.example.Other");

    // No installed application could start this again, so it has no pin.
    auto *otherSurface = new FakeShellSurface;
    otherSurface->setApplicationId(other);
    manager.addWindow(otherSurface);
    QVERIFY(openRunningMenu(shell, other));
    QVERIFY(runningMenuItem(shell, QStringLiteral("Close app")).isValid());
    QVERIFY(!runningMenuItem(shell, QStringLiteral("Pin to Deskbar")).isValid());
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QVERIFY(shell.handleKeyPress(&escape));

    auto *preferencesSurface = new FakeShellSurface;
    preferencesSurface->setApplicationId(desktop);
    preferencesSurface->setTitle(QStringLiteral("Desktop"));
    bqs::wm::Window *preferences = manager.addWindow(preferencesSurface);
    QCOMPARE(deskbarRowIds(shell), (QStringList{other, desktop}));
    QVERIFY(openRunningMenu(shell, desktop));
    QVERIFY(clickRunningMenuItem(shell, QStringLiteral("Pin to Deskbar")));
    QCOMPARE(shell.pinnedApplications(), QStringList{desktop});
    QCOMPARE(bqs::settings::DeskbarSettings::load(pins).pinned, QStringList{desktop});
    // Pins come first, ahead of what was running before.
    QCOMPARE(deskbarRowIds(shell), (QStringList{desktop, other}));
    QVERIFY(deskbarRow(shell, desktop)->isRunning());
    QVERIFY(openRunningMenu(shell, desktop));
    QVERIFY(runningMenuItem(shell, QStringLiteral("Unpin from Deskbar")).isValid());
    QVERIFY(shell.handleKeyPress(&escape));

    // The last window goes; the pin stays, with no window list to open.
    manager.removeWindow(preferences);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    RunningAppWidget *row = deskbarRow(shell, desktop);
    QVERIFY(row);
    QVERIFY(!row->isRunning());
    QCOMPARE(row->text(), QStringLiteral("Desktop"));
    QSignalSpy started(&shell, &Shell::preferencesRequested);
    QVERIFY(clickDeskbar(shell, row));
    QCOMPARE(started.size(), 1);
    QCOMPARE(started.first().first().toString(), desktop);
    QVERIFY(!deskbarRow(shell, desktop)->isChecked());

    // A pin with nothing running offers to start it, or to let it go.
    QVERIFY(openRunningMenu(shell, desktop));
    QVERIFY(clickRunningMenuItem(shell, QStringLiteral("Open")));
    QCOMPARE(started.size(), 2);
    QVERIFY(openRunningMenu(shell, desktop));
    QVERIFY(clickRunningMenuItem(shell, QStringLiteral("Unpin from Deskbar")));
    QVERIFY(shell.pinnedApplications().isEmpty());
    QCOMPARE(deskbarRowIds(shell), QStringList{other});
    QVERIFY(bqs::settings::DeskbarSettings::load(pins).pinned.isEmpty());
}

/*
 * Pins are read when the shell starts, and the launcher pins what is not
 * running: right-click an application, or Menu on the selected one.
 */
void ShellServicesTest::launcherPinsAndSavedPins()
{
    const ScopedPinsFile file;
    const QString pins = file.path();
    const QString desktop = QStringLiteral("bqs-desktop-settings");
    const QString missing = QStringLiteral("bqs-no-such-application.desktop");
    bqs::settings::DeskbarSettings saved;
    saved.pinned = {missing, desktop};
    QVERIFY(saved.save());

    bqs::deco::Decoration decoration(QApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    manager.setOutputSize(QSize(800, 600));
    Shell shell(&manager, QStringLiteral("wayland-bqs-test"));
    shell.setOutputSize(QSize(800, 600));
    QCOMPARE(shell.pinnedApplications(), saved.pinned);
    // An uninstalled application's pin is kept, but has no row.
    QCOMPARE(deskbarRowIds(shell), QStringList{desktop});

    const auto openLauncher = [&shell] {
        auto *start = shell.deskbar()->findChild<DeskbarButton *>(QStringLiteral("deskbarStartButton"));
        return start && clickDeskbar(shell, start) && visibleMenu(shell)
               && visibleMenu(shell)->mode() == MenuView::Mode::Launcher;
    };

    // Right-click unpins it...
    QVERIFY(openLauncher());
    typeIntoShell(shell, QStringLiteral("wallpaper"));
    QPoint position;
    QVERIFY(launcherItem(shell, QStringLiteral("Desktop"), &position).isValid());
    QVERIFY(shell.handlePointerPress(position, Qt::RightButton));
    QVERIFY(shell.handlePointerRelease(position, Qt::RightButton));
    QCoreApplication::processEvents();
    QCOMPARE(visibleMenu(shell)->mode(), MenuView::Mode::Popup);
    QVERIFY(runningMenuItem(shell, QStringLiteral("Open")).isValid());
    QVERIFY(clickRunningMenuItem(shell, QStringLiteral("Unpin from Deskbar")));
    QCOMPARE(shell.pinnedApplications(), QStringList{missing});
    QVERIFY(deskbarRowIds(shell).isEmpty());

    // ...and the Menu key pins it again, at the end.
    QVERIFY(openLauncher());
    typeIntoShell(shell, QStringLiteral("wallpaper"));
    QVERIFY(launcherItem(shell, QStringLiteral("Desktop"), &position).isValid());
    QVERIFY(shell.handlePointerMove(position));
    QKeyEvent menuKey(QEvent::KeyPress, Qt::Key_Menu, Qt::NoModifier);
    QVERIFY(shell.handleKeyPress(&menuKey));
    QCoreApplication::processEvents();
    QVERIFY(selectRunningMenuItem(shell, QStringLiteral("Pin to Deskbar")));
    QCOMPARE(shell.pinnedApplications(), (QStringList{missing, desktop}));
    QCOMPARE(bqs::settings::DeskbarSettings::load(pins).pinned, (QStringList{missing, desktop}));
    QCOMPARE(deskbarRowIds(shell), QStringList{desktop});
}

void ShellServicesTest::shellLayerDamage()
{
    OpaqueLayer layer;
    layer.resize(300, 400);
    auto *label = new QLabel(QStringLiteral("before"), &layer);
    label->setGeometry(10, 10, 200, 20);
    auto *box = new QWidget(&layer);
    box->setAutoFillBackground(true);
    QPalette boxPalette = box->palette();
    boxPalette.setColor(QPalette::Window, QColor(200, 60, 30));
    box->setPalette(boxPalette);
    box->setGeometry(10, 40, 40, 40);
    // A scroll area moves its contents widget; a list view scrolls its viewport,
    // whose paint events QAbstractScrollArea's own filter consumes. Both are
    // opaque, which is when Qt would blit instead of repainting.
    auto *scroll = new QScrollArea(&layer);
    scroll->setGeometry(10, 100, 130, 120);
    auto *contents = new QWidget;
    contents->resize(100, 600);
    for (int row = 0; row < 30; ++row)
        (new QLabel(QStringLiteral("row %1").arg(row), contents))->setGeometry(0, row * 20, 100, 20);
    scroll->setWidget(contents);
    auto *list = new QListView(&layer);
    list->setGeometry(150, 100, 130, 120);
    QStringList rows;
    for (int row = 0; row < 40; ++row)
        rows.append(QStringLiteral("item %1").arg(row));
    auto *model = new QStringListModel(rows, list);
    list->setModel(model);
    layer.show();
    QCoreApplication::processEvents();

    // Every step is checked against a whole render. That render sends paint
    // events too, so the layer counts it as damage; the second backingImage()
    // clears it before the next step.
    const auto step = [&layer](const char *what, bool partial) {
        // Showing a child posts an UpdateLater, which posts the UpdateRequest
        // that repaints it: each takes a turn of the event loop.
        for (int turn = 0; turn < 4; ++turn)
            QCoreApplication::processEvents();
        const quint64 before = layer.revision();
        const QImage incremental = layer.backingImage(1.0).copy();
        const QRegion damage = layer.revisionDamage();
        const QImage expected = wholeLayer(layer);
        layer.backingImage(1.0);
        if (incremental != expected) {
            QRect wrong;
            for (int y = 0; y < expected.height(); ++y)
                for (int x = 0; x < expected.width(); ++x)
                    if (incremental.pixel(x, y) != expected.pixel(x, y))
                        wrong |= QRect(x, y, 1, 1);
            QString damageText;
            QDebug(&damageText) << damage << wrong;
            return QStringLiteral("%1: the layer differs from a whole render %2").arg(QLatin1String(what), damageText);
        }
        if (layer.revision() == before)
            return QStringLiteral("%1: no new revision").arg(QLatin1String(what));
        if (partial && damage.boundingRect() == QRect(QPoint(0, 0), layer.size()))
            return QStringLiteral("%1: re-rendered whole").arg(QLatin1String(what));
        return QString();
    };
    QCOMPARE(step("show", false), QString());

    label->setText(QStringLiteral("after"));
    QCOMPARE(step("text", true), QString());

    box->move(60, 40);
    QCOMPARE(step("move", true), QString());

    scroll->verticalScrollBar()->setValue(90);
    QCOMPARE(step("scroll area", true), QString());

    list->verticalScrollBar()->setValue(7);
    QCOMPARE(step("list view", true), QString());

    box->hide();
    QCOMPARE(step("hide", true), QString());

    box->show();
    QCOMPARE(step("show child", true), QString());

    delete label;
    QCOMPARE(step("delete", true), QString());

    // Opaque, so Qt repaints it without its parent: the damage can only come
    // from the new child's own paint event.
    auto *added = new QLabel(QStringLiteral("added"), &layer);
    added->setAutoFillBackground(true);
    added->setGeometry(10, 300, 200, 20);
    added->show();
    QCOMPARE(step("add", true), QString());

    added->setText(QStringLiteral("added and changed"));
    QCOMPARE(step("text of an added child", true), QString());

    layer.resize(280, 380);
    QCOMPARE(step("resize", false), QString());

    // The switches are the shell's; a launched client scrolls the fast way.
    QCOMPARE(qgetenv("QT_NO_FAST_MOVE"), QByteArray("1"));
    const Session session(QStringLiteral("wayland-bqs-test"));
    QVERIFY(!session.environment().contains(QStringLiteral("QT_NO_FAST_MOVE")));
    QVERIFY(!session.environment().contains(QStringLiteral("QT_NO_FAST_SCROLL")));
}

void ShellServicesTest::launcherHoverDamage()
{
    MenuView menu;
    QList<MenuItem> items;
    for (int row = 0; row < 12; ++row)
        items.append(MenuItem::launcher(QStringLiteral("Application %1").arg(row),
                                        QStringLiteral("Description %1").arg(row), row, {}, {}));
    menu.setLauncherItems(items);
    menu.resize(menu.preferredSize());
    menu.show();
    for (int turn = 0; turn < 4; ++turn)
        QCoreApplication::processEvents();
    menu.backingImage(1.0);
    const quint64 initialRevision = menu.revision();
    menu.clearHighlight();
    for (int turn = 0; turn < 4; ++turn)
        QCoreApplication::processEvents();
    menu.backingImage(1.0);
    QCOMPARE(menu.revision(), initialRevision);

    auto *launcher = menu.findChild<LauncherView *>();
    auto *appView = menu.findChild<QListView *>(QStringLiteral("appView"));
    QVERIFY(launcher);
    QVERIFY(appView);
    const QModelIndex next = appView->model()->index(2, 0);
    QVERIFY(next.isValid());
    const QPoint hover = appView->viewport()->mapTo(launcher, appView->visualRect(next).center());
    launcher->handleMouseMove(hover);
    for (int turn = 0; turn < 4; ++turn)
        QCoreApplication::processEvents();

    const quint64 before = menu.revision();
    const QImage incremental = menu.backingImage(1.0).copy();
    const QRegion damage = menu.revisionDamage();
    const QImage expected = wholeLayer(menu);
    QCOMPARE(appView->currentIndex(), next);
    QVERIFY(menu.revision() > before);
    QVERIFY(!damage.isEmpty());
    QVERIFY(damage.boundingRect() != menu.rect());
    QCOMPARE(incremental, expected);

    menu.backingImage(1.0);
    menu.clearHighlight();
    for (int turn = 0; turn < 4; ++turn)
        QCoreApplication::processEvents();
    const QImage resetImage = menu.backingImage(1.0).copy();
    const QRegion resetDamage = menu.revisionDamage();
    QCOMPARE(resetImage, wholeLayer(menu));
    QVERIFY(!resetDamage.isEmpty());
    QVERIFY(resetDamage.boundingRect() != menu.rect());

    // Shell::deliverMouse sends the move to the deepest child, normally the
    // list viewport. Exercise that route as well as the menu's own handler.
    menu.backingImage(1.0);
    QSignalSpy fullUpdate(launcher, &LauncherView::needsUpdate);
    const QModelIndex hovered = appView->model()->index(3, 0);
    const QPoint viewportPos = appView->visualRect(hovered).center();
    const QPoint globalPos = appView->viewport()->mapToGlobal(viewportPos);
    QMouseEvent move(QEvent::MouseMove, QPointF(viewportPos), QPointF(viewportPos), QPointF(globalPos),
                     Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(appView->viewport(), &move);
    for (int turn = 0; turn < 4; ++turn)
        QCoreApplication::processEvents();
    const quint64 hoverBefore = menu.revision();
    const QImage hoverImage = menu.backingImage(1.0).copy();
    const QRegion hoverDamage = menu.revisionDamage();
    const QImage hoverExpected = wholeLayer(menu);
    QVERIFY(menu.revision() > hoverBefore);
    QVERIFY(!hoverDamage.isEmpty());
    QVERIFY(hoverDamage.boundingRect() != menu.rect());
    QCOMPARE(fullUpdate.count(), 0);
    QCOMPARE(hoverImage, hoverExpected);
}

void ShellServicesTest::menuIcons()
{
    QPixmap pixmap(16, 16);
    pixmap.fill(QColor(255, 0, 255));

    MenuView menu;
    menu.setItems({ MenuItem::action(QStringLiteral("Application"), 1, true, false, 0, QIcon(pixmap)) });
    menu.resize(menu.preferredSize());
    const QImage &image = menu.backingImage(1.0);
    bool foundIconPixel = false;
    for (int y = 0; y < image.height() && !foundIconPixel; ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (image.pixelColor(x, y) == QColor(255, 0, 255)) {
                foundIconPixel = true;
                break;
            }
        }
    }
    QVERIFY(foundIconPixel);

    QPixmap secondPixmap(16, 16);
    secondPixmap.fill(QColor(0, 255, 255));
    menu.setLauncherItems(
            { MenuItem::launcher(QStringLiteral("Alpha Editor"), QStringLiteral("Edit text"), 10,
                                 { QStringLiteral("Utility") }, {}, QIcon(pixmap)),
              MenuItem::launcher(QStringLiteral("Database Browser"), QStringLiteral("Browse databases"), 11,
                                 { QStringLiteral("Development") }, {}, QIcon(secondPixmap)) });
    QCOMPARE(menu.preferredSize(), QSize(620, 520));
    menu.resize(menu.preferredSize());
    QVERIFY(!menu.backingImage(1.0).isNull());

    QSignalSpy launched(&menu, &MenuView::triggered);
    QKeyEvent search(QEvent::KeyPress, Qt::Key_B, Qt::NoModifier, QStringLiteral("b"));
    QVERIFY(menu.handleKey(&search));
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QVERIFY(menu.handleKey(&enter));
    QCOMPARE(launched.count(), 1);
    QCOMPARE(launched.first(), QVariantList({ 11 }));

    // Test mouse events on launcher (verify no recursive event loop)
    QMouseEvent moveEvent(QEvent::MouseMove, QPointF(250, 100), QPointF(250, 100), QPointF(250, 100),
                          Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&menu, &moveEvent);

    // Test mouse move and release on popup menu
    menu.setItems({ MenuItem::action(QStringLiteral("Action 1"), 42) });
    menu.resize(menu.preferredSize());
    QCoreApplication::sendEvent(&menu, &moveEvent);

    QSignalSpy popupSpy(&menu, &MenuView::triggered);
    QMouseEvent popupRelease(QEvent::MouseButtonRelease, QPointF(10, 10), QPointF(10, 10), QPointF(10, 10),
                             Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&menu, &popupRelease);
    QCOMPARE(popupSpy.count(), 1);
    QCOMPARE(popupSpy.first(), QVariantList({ 42 }));
}

void ShellServicesTest::cursorSpritesFollowQtShapes()
{
    using bqs::platform::cursorSprite;
    const QImage hand(QStringLiteral(":/bqs/cursors/Pointer.png"));
    QCOMPARE(hand.size(), QSize(32, 32));
    QCOMPARE(cursorSprite(Qt::ArrowCursor).image, hand.convertToFormat(QImage::Format_ARGB32));
    QCOMPARE(cursorSprite(Qt::ArrowCursor).hotspot, QPoint(2, 2));
    QCOMPARE(cursorSprite(Qt::ForbiddenCursor).image, cursorSprite(Qt::ArrowCursor).image);
    QVERIFY(cursorSprite(Qt::BlankCursor).image.isNull());
}

void ShellServicesTest::applicationIcons()
{
    configureApplicationIconTheme();
    QVERIFY(QIcon::themeSearchPaths().contains(QStringLiteral("/usr/share/icons")));
    QVERIFY(!applicationIcon(QStringLiteral("system-file-manager")).isNull());
    QVERIFY(!applicationIcon(QStringLiteral("idle")).isNull());
}

void ShellServicesTest::iconThemeSelection()
{
    // Qt's generic platform theme - all B.QS gets, as XDG_CURRENT_DESKTOP=BQS -
    // names "hicolor", which has no folders, MIME types or menu categories.
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QDir icons(root.path());
    const auto writeTheme = [&icons](const QString &name, const QByteArray &body) {
        QVERIFY(icons.mkpath(name + QStringLiteral("/apps/32")));
        QFile index(icons.filePath(name + QStringLiteral("/index.theme")));
        QVERIFY(index.open(QIODevice::WriteOnly));
        index.write(body);
    };
    writeTheme(QStringLiteral("BQSTestIcons"),
               "[Icon Theme]\nName=BQS test icons\nDirectories=apps/32\n\n[apps/32]\nSize=32\nType=Fixed\n");
    // A cursor theme has an index.theme but no icon directories.
    writeTheme(QStringLiteral("BQSTestCursors"), "[Icon Theme]\nName=BQS test cursors\nInherits=BQSTestIcons\n");
    QImage image(32, 32, QImage::Format_ARGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(icons.filePath(QStringLiteral("BQSTestIcons/apps/32/applications-games.png"))));
    QVERIFY(image.save(icons.filePath(QStringLiteral("BQSTestIcons/apps/32/applications-games-symbolic.png"))));

    const QStringList oldPaths = QIcon::themeSearchPaths();
    const QString oldTheme = QIcon::themeName();
    const QString oldFallback = QIcon::fallbackThemeName();
    const auto restore = qScopeGuard([&] {
        QIcon::setThemeSearchPaths(oldPaths);
        QIcon::setThemeName(oldTheme);
        QIcon::setFallbackThemeName(oldFallback);
    });
    QIcon::setThemeSearchPaths(QStringList{root.path()} + oldPaths);
    QIcon::setThemeName(QStringLiteral("hicolor"));
    QIcon::setFallbackThemeName(QStringLiteral("hicolor"));

    const QStringList installed = installedIconThemes();
    QVERIFY(installed.contains(QStringLiteral("BQSTestIcons")));
    QVERIFY(!installed.contains(QStringLiteral("BQSTestCursors")));
    QVERIFY(!installed.contains(QStringLiteral("hicolor")));

    configureApplicationIconTheme(QStringLiteral("BQSTestIcons"));
    QCOMPARE(QIcon::themeName(), QStringLiteral("BQSTestIcons"));
    QVERIFY(QIcon::fallbackThemeName() != QStringLiteral("BQSTestIcons"));
    // Menus get the full-colour variant of a "-symbolic" directory icon.
    QCOMPARE(themedIcon({QStringLiteral("applications-games-symbolic")}).name(), QStringLiteral("applications-games"));
    QCOMPARE(themedIcon({QStringLiteral("bqs-no-such-icon"), QStringLiteral("applications-games")}).name(),
             QStringLiteral("applications-games"));
    QVERIFY(themedIcon({QStringLiteral("bqs-no-such-icon")}).isNull());

    // An uninstalled choice must not leave B.QS on bare hicolor.
    configureApplicationIconTheme(QStringLiteral("bqs-not-installed"));
    QVERIFY(QIcon::themeName() != QStringLiteral("bqs-not-installed"));
    QVERIFY(installedIconThemes().contains(QIcon::themeName()));
}

void ShellServicesTest::trayKnobbles()
{
    TrayWidget tray(nullptr);
    tray.resize(136, 24);
    QImage image(tray.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    tray.render(&image);

    QCOMPARE(image.pixelColor(3, 4), bqs::look::light(bqs::look::deskbarTray()));
    QCOMPARE(image.pixelColor(4, 4), bqs::look::shadow(bqs::look::deskbarTray()));
}

void ShellServicesTest::windowMappingLifecycle()
{
    bqs::deco::Decoration decoration(QApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    auto *surface = new FakeShellSurface;
    QPointer<bqs::wm::Window> window = manager.addWindow(surface);
    QCOMPARE(manager.windowsInCreationOrder().size(), 1);

    surface->setMapped(false);
    QVERIFY(manager.windowsInCreationOrder().isEmpty());
    QVERIFY(window);

    surface->setMapped(true);
    QCOMPARE(manager.windowsInCreationOrder().size(), 1);
    QCOMPARE(manager.windowsInCreationOrder().first(), window.data());

    // Some QtWayland teardown paths update hasContent() without forwarding its
    // change signal. The frame reconciliation must still remove the final app.
    surface->setMappedSilently(false);
    manager.updateForFrame();
    QVERIFY(manager.windowsInCreationOrder().isEmpty());
    surface->setMappedSilently(true);
    manager.updateForFrame();
    QCOMPARE(manager.windowsInCreationOrder().size(), 1);

    surface->closeRole();
    QVERIFY(manager.windowsInCreationOrder().isEmpty());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(window.isNull());
}

void ShellServicesTest::shorteningTitleDamagesOldTab()
{
    bqs::deco::Decoration decoration(QApplication::font());
    auto *surface = new FakeShellSurface;
    surface->setTitle(QStringLiteral("A much longer editor window title"));
    bqs::wm::Window window(surface, &decoration);
    window.setPosition(QPoint(80, 70));
    const QRect oldTab = window.tabRect();
    (void)window.takeDamage();

    surface->setTitle(QStringLiteral("Editor"));
    const QRect newTab = window.tabRect();
    QVERIFY(oldTab.width() > newTab.width());
    QCOMPARE(window.takeDamage(), QRegion(oldTab));
}

void ShellServicesTest::windowUnmapDamagesPaintedDecoration()
{
    bqs::deco::Decoration decoration(QApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    auto *surface = new FakeShellSurface;
    bqs::wm::Window *window = manager.addWindow(surface);
    window->setPosition(QPoint(80, 70));

    const QRect paintedFrame = window->frameRect();
    QVERIFY(paintedFrame != window->clientRect());
    (void)manager.takeDamage(); // records the geometry that a frame painted

    // Real SDL teardown drops xdg-decoration before the unmap notification.
    // No decorationChanged signal is guaranteed at that point.
    surface->setDecoratedSilently(false);
    surface->setMapped(false);

    const QRegion removalDamage = manager.takeDamage();
    QVERIFY(removalDamage.contains(paintedFrame));
}

void ShellServicesTest::windowRemovalAfterRoleDestruction()
{
    bqs::deco::Decoration decoration(QApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    auto *surface = new FakeShellSurface;
    QPointer<bqs::wm::Window> window = manager.addWindow(surface);
    window->setPosition(QPoint(80, 70));
    const QRect paintedFrame = window->frameRect();
    (void)manager.takeDamage();

    // Qt can destroy the wl_surface resource before the xdg role wrapper.
    // Removal must use the saved painted geometry, without reading that role.
    surface->markRoleUnavailable();
    surface->closeRole();

    QCOMPARE(surface->readsAfterRoleGone(), 0);
    QVERIFY(manager.takeDamage().contains(paintedFrame));
    QVERIFY(manager.windowsInCreationOrder().isEmpty());
    QCOMPARE(manager.activeWindow(), nullptr);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(window.isNull());
}

void ShellServicesTest::largeInteractiveResizeConfigures()
{
    bqs::deco::Decoration decoration(QApplication::font());
    auto *surface = new FakeShellSurface;
    bqs::wm::Window window(surface, &decoration);
    window.setTargetSize(QSize(1600, 800));
    window.setInteractive(true, Qt::RightEdge);
    window.flushConfigure();
    QCOMPARE(surface->configureCount(), 1);

    window.setTargetSize(QSize(1700, 800));
    window.flushConfigure();
    QCOMPARE(window.size(), QSize(1700, 800)); // the frame follows the pointer
    QCOMPARE(surface->configureCount(), 1); // the client is not asked to repaint yet

    QTest::qWait(110);
    window.flushConfigure();
    QCOMPARE(surface->configureCount(), 2);
    QCOMPARE(surface->configuredSize(), QSize(1700, 800));

    window.setTargetSize(QSize(1750, 800));
    window.flushConfigure();
    QCOMPARE(surface->configureCount(), 2);
    window.requestConfigure();
    window.flushConfigure();
    QCOMPARE(surface->configureCount(), 3); // explicit replies bypass the limit

    window.setTargetSize(QSize(1780, 800));
    window.flushConfigure();
    QCOMPARE(surface->configureCount(), 3);
    window.setInteractive(false);
    window.flushConfigure();
    QCOMPARE(surface->configuredSize(), QSize(1780, 800));
    QVERIFY(!surface->configuredResizing());

    window.setTargetSize(QSize(640, 400));
    window.setInteractive(true, Qt::RightEdge);
    window.flushConfigure();
    const int smallConfigureCount = surface->configureCount();
    window.setTargetSize(QSize(650, 400));
    window.flushConfigure();
    QCOMPARE(surface->configureCount(), smallConfigureCount + 1);
}

void ShellServicesTest::rgba8888ConversionMatchesQt()
{
    // The one-pass upload conversion must produce exactly the texels of Qt's
    // copy().convertToFormat() it replaced, for an offset sub-rectangle.
    QImage premultiplied(7, 5, QImage::Format_ARGB32_Premultiplied);
    QImage rgb32(7, 5, QImage::Format_RGB32);
    for (int y = 0; y < 5; ++y) {
        for (int x = 0; x < 7; ++x) {
            const quint32 a = quint32(0x20 + 29 * (x + 7 * y)) & 0xff;
            const quint32 r = (a * quint32(x + 1)) / 8, g = (a * quint32(y + 1)) / 6, b = a / 2;
            reinterpret_cast<quint32 *>(premultiplied.scanLine(y))[x] = (a << 24) | (r << 16) | (g << 8) | b;
            reinterpret_cast<quint32 *>(rgb32.scanLine(y))[x] = 0xff000000u | (r << 16) | (g << 8) | b;
        }
    }
    const QRect rect(2, 1, 4, 3);
    for (const QImage &source : { premultiplied, rgb32 }) {
        QVERIFY(bqs::canConvertToRgba8888(source.format()));
        const QImage expected = source.copy(rect).convertToFormat(QImage::Format_RGBA8888_Premultiplied);
        std::vector<quint32> texels(size_t(rect.width()) * rect.height());
        bqs::convertToRgba8888(source, rect, texels.data());
        for (int y = 0; y < rect.height(); ++y)
            QCOMPARE(QByteArray(reinterpret_cast<const char *>(texels.data() + y * rect.width()), rect.width() * 4),
                     QByteArray(reinterpret_cast<const char *>(expected.constScanLine(y)), rect.width() * 4));
    }

    // XRGB's top byte is undefined; the conversion makes the texel opaque.
    QImage xrgb(1, 1, QImage::Format_RGB32);
    reinterpret_cast<quint32 *>(xrgb.scanLine(0))[0] = 0x00123456u;
    quint32 texel = 0;
    bqs::convertToRgba8888(xrgb, QRect(0, 0, 1, 1), &texel);
    const uchar *bytes = reinterpret_cast<const uchar *>(&texel);
    QCOMPARE(int(bytes[0]), 0x12);
    QCOMPARE(int(bytes[1]), 0x34);
    QCOMPARE(int(bytes[2]), 0x56);
    QCOMPARE(int(bytes[3]), 0xff);

    QVERIFY(!bqs::canConvertToRgba8888(QImage::Format_ARGB32));
}

void ShellServicesTest::surfaceViewAccumulatesCommitDamage()
{
    // Two commits before one compositor frame: a menu moving its hover from
    // one item to the next. The renderer updates its texture from the latched
    // buffer only inside currentDamage(), so both commits' damage must be in it.
    bqs::SurfaceView view(nullptr);
    const QRect firstItem(0, 0, 100, 20);
    const QRect secondItem(0, 20, 100, 20);
    view.bufferCommitted(QWaylandBufferRef(), QRegion(firstItem));
    view.bufferCommitted(QWaylandBufferRef(), QRegion(secondItem));
    QVERIFY(view.advance());
    QVERIFY(view.currentDamage().contains(firstItem));
    QVERIFY(view.currentDamage().contains(secondItem));

    // Nothing new to latch: the latched buffer keeps its damage.
    QVERIFY(!view.advance());
    QVERIFY(view.currentDamage().contains(firstItem));

    // The next latch carries only what was committed after the previous one.
    const QRect later(40, 60, 10, 10);
    view.bufferCommitted(QWaylandBufferRef(), QRegion(later));
    QVERIFY(view.advance());
    QCOMPARE(view.currentDamage(), QRegion(later));
}

void ShellServicesTest::surfaceViewViewportScale()
{
    using bqs::SurfaceView;
    const QSize buffer(1280, 1024);
    const QRectF whole(0, 0, 1280, 1024);
    // No viewport: the damage is trustworthy.
    QVERIFY(!SurfaceView::isViewportScaled(buffer, 1, whole, QSize(1280, 1024)));
    // An integer buffer scale QtWayland transforms itself.
    QVERIFY(!SurfaceView::isViewportScaled(buffer, 2, QRectF(0, 0, 640, 512), QSize(640, 512)));
    // SDL's emulated mode: scaled to the output, with or without the aspect.
    QVERIFY(SurfaceView::isViewportScaled(buffer, 1, whole, QSize(1920, 1080)));
    QVERIFY(SurfaceView::isViewportScaled(buffer, 1, whole, QSize(1350, 1080)));
    // A crop is a viewport too.
    QVERIFY(SurfaceView::isViewportScaled(buffer, 1, QRectF(0, 0, 640, 480), QSize(640, 480)));
    QVERIFY(!SurfaceView::isViewportScaled(QSize(), 1, whole, QSize(1920, 1080)));
}

void ShellServicesTest::minimizedWindowLifecycle()
{
    bqs::deco::Decoration decoration(QApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    auto *firstSurface = new FakeShellSurface;
    auto *secondSurface = new FakeShellSurface;
    secondSurface->setProcessId(4242);
    bqs::wm::Window *first = manager.addWindow(firstSurface);
    bqs::wm::Window *second = manager.addWindow(secondSurface);

    QCOMPARE(manager.windows().size(), 2);
    QCOMPARE(manager.windowsInCreationOrder().size(), 2);
    QCOMPARE(manager.activeWindow(), second);

    secondSurface->requestMinimize();
    QVERIFY(second->isMinimized());
    QCOMPARE(manager.windows(), QList<bqs::wm::Window *>({ first }));
    QCOMPARE(manager.windowsInCreationOrder().size(), 2);
    QCOMPARE(manager.activeWindow(), first);

    QVERIFY(!manager.activateMinimizedForProcess(7));
    QVERIFY(manager.activateMinimizedForProcess(4242));
    QVERIFY(!second->isMinimized());
    QCOMPARE(manager.windows().size(), 2);
    QCOMPARE(manager.windows().last(), second);
    QCOMPARE(manager.activeWindow(), second);

    manager.setMinimized(second, true);
    secondSurface->setMapped(false);
    QVERIFY(!manager.windowsInCreationOrder().contains(second));

    secondSurface->setMapped(true);
    QVERIFY(!second->isMinimized());
    QVERIFY(manager.windows().contains(second));
    QVERIFY(manager.windowsInCreationOrder().contains(second));
}

void ShellServicesTest::modalDialogStacking()
{
    bqs::deco::Decoration decoration(QApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    manager.setOutputSize(QSize(1024, 768));

    auto *parentSurface = new FakeShellSurface;
    parentSurface->setTitle(QStringLiteral("Main Window"));
    bqs::wm::Window *parent = manager.addWindow(parentSurface);
    parent->setPosition(QPoint(500, 100));

    auto *dialogSurface = new FakeShellSurface;
    dialogSurface->setTitle(QStringLiteral("Modal Dialog"));
    dialogSurface->setParentShellSurface(parentSurface);
    dialogSurface->setModal(true);
    bqs::wm::Window *dialog = manager.addWindow(dialogSurface);
    dialog->setPosition(QPoint(100, 100));

    auto *otherSurface = new FakeShellSurface;
    otherSurface->setTitle(QStringLiteral("Other Window"));
    bqs::wm::Window *other = manager.addWindow(otherSurface);
    other->setPosition(QPoint(300, 300));

    // Stacking is [parent, dialog, other]
    QCOMPARE(manager.windows().size(), 3);
    QCOMPARE(manager.windows().at(0), parent);
    QCOMPARE(manager.windows().at(1), dialog);
    QCOMPARE(manager.windows().at(2), other);
    QCOMPARE(manager.activeWindow(), other);

    // Verify parentOf and findModalChild
    QCOMPARE(manager.parentOf(dialog), parent);
    QCOMPARE(manager.findModalChild(parent), dialog);
    QCOMPARE(manager.findModalChild(other), nullptr);

    // Clicking / activating parent window:
    // Modal dialog must stay ON TOP of parent and receive focus!
    manager.activate(parent);
    QCOMPARE(manager.activeWindow(), dialog);
    // parent and dialog raised above other: [other, parent, dialog]
    QCOMPARE(manager.windows().size(), 3);
    QCOMPARE(manager.windows().at(0), other);
    QCOMPARE(manager.windows().at(1), parent);
    QCOMPARE(manager.windows().at(2), dialog);

    // Raising parent directly: dialog must still stay above parent!
    manager.raise(parent);
    QCOMPARE(manager.windows().last(), dialog);
    QVERIFY(manager.windows().indexOf(dialog) > manager.windows().indexOf(parent));

    // Pointer press on parent window client area while modal dialog is open:
    // Must swallow click (return true) and keep dialog active!
    const QPoint parentCenter = parent->clientRect().center();
    QVERIFY(manager.pointerPress(parentCenter, Qt::LeftButton));
    QCOMPARE(manager.activeWindow(), dialog);
    QCOMPARE(manager.windows().last(), dialog);

    // Minimize parent window: dialog must also be minimized!
    manager.setMinimized(parent, true);
    QVERIFY(parent->isMinimized());
    QVERIFY(dialog->isMinimized());
    QCOMPARE(manager.windows(), QList<bqs::wm::Window *>({ other }));
    QCOMPARE(manager.activeWindow(), other);

    // Restore parent window: dialog must also be restored and stay on top!
    manager.setMinimized(parent, false);
    QVERIFY(!parent->isMinimized());
    QVERIFY(!dialog->isMinimized());
    QCOMPARE(manager.windows().last(), dialog);
    QVERIFY(manager.windows().indexOf(dialog) > manager.windows().indexOf(parent));
    QCOMPARE(manager.activeWindow(), dialog);
}

void ShellServicesTest::undecoratedWindowLifecycle()
{
    bqs::deco::Decoration decoration(QApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    manager.setOutputSize(QSize(1024, 768));

    auto *surface = new FakeShellSurface;
    surface->setTitle(QStringLiteral("Undecorated Window"));
    surface->setDecorated(false);
    bqs::wm::Window *window = manager.addWindow(surface);
    window->setPosition(QPoint(50, 50));

    QVERIFY(!window->isDecorated());
    QCOMPARE(window->frameRect(), window->clientRect());
    QCOMPARE(window->bodyRect(), window->clientRect());
    QVERIFY(window->tabRect().isEmpty());
    QVERIFY(window->tabImage(1.0).isNull());

    // Hit test inside client area
    const auto hit = manager.hitTest(QPoint(60, 60));
    QCOMPARE(hit.window, window);
    QCOMPARE(hit.region, bqs::deco::Region::Client);

    // Hit test above client area (where a tab would normally be on a decorated window):
    // Should be None for an undecorated window!
    const auto hitAbove = manager.hitTest(QPoint(60, 40));
    QCOMPARE(hitAbove.region, bqs::deco::Region::None);

    // Dynamically toggle decoration back on
    surface->setDecorated(true);
    QVERIFY(window->isDecorated());
    QVERIFY(window->frameRect() != window->clientRect());
    QVERIFY(!window->tabRect().isEmpty());
    QVERIFY(!window->tabImage(1.0).isNull());
}

void ShellServicesTest::desktopEntrySpecCompliance()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString dir = temporary.path();

    // 1. Whitespace around '=' and Desktop Actions
    const QString spacedDesktop = dir + QStringLiteral("/spaced.desktop");
    const QString spacedContent = QStringLiteral(
        "[Desktop Entry]\n"
        "Type = Application\n"
        "Name = Spaced App\n"
        "Name[ro] = Aplicatie Cu Spatii\n"
        "Exec = /bin/true %u\n"
        "Categories = Utility; Development;\n"
        "Actions = Edit;New;\n"
        "StartupNotify = true\n"
        "StartupWMClass = spaced-wm\n"
        "\n"
        "[Desktop Action Edit]\n"
        "Name = Edit File\n"
        "Exec = /bin/editor %u\n"
        "Icon = document-edit\n"
        "\n"
        "[Desktop Action New]\n"
        "Name = New Window\n"
        "Exec = /bin/editor --new-window\n"
        "Icon = window-new\n"
    );
    QVERIFY(writeFile(spacedDesktop, spacedContent));

    auto parsed = DesktopEntry::read(spacedDesktop, QStringLiteral("spaced.desktop"), { QStringLiteral("BQS") }, { QStringLiteral("ro") });
    QVERIFY(parsed.application.has_value());
    QCOMPARE(parsed.application->name, QStringLiteral("Aplicatie Cu Spatii"));
    QCOMPARE(parsed.application->exec, QStringLiteral("/bin/true %u"));
    QCOMPARE(parsed.application->categories, QStringList({ QStringLiteral("Utility"), QStringLiteral("Development") }));
    QVERIFY(parsed.application->startupNotify);
    QCOMPARE(parsed.application->startupWMClass, QStringLiteral("spaced-wm"));
    QCOMPARE(parsed.application->actions.size(), 2);
    QCOMPARE(parsed.application->actions.at(0).id, QStringLiteral("Edit"));
    QCOMPARE(parsed.application->actions.at(0).name, QStringLiteral("Edit File"));
    QCOMPARE(parsed.application->actions.at(0).exec, QStringLiteral("/bin/editor %u"));
    QCOMPARE(parsed.application->actions.at(0).icon, QStringLiteral("document-edit"));
    QCOMPARE(parsed.application->actions.at(1).id, QStringLiteral("New"));

    // 2. DirectoryEntry (.directory reading)
    const QString dirFile = dir + QStringLiteral("/test.directory");
    const QString dirContent = QStringLiteral(
        "[Desktop Entry]\n"
        "Type = Directory\n"
        "Name = Custom Folder\n"
        "Name[ro] = Dosar Personalizat\n"
        "Comment = Folder description\n"
        "Icon = folder-custom\n"
    );
    QVERIFY(writeFile(dirFile, dirContent));

    auto dirMeta = DesktopEntry::readDirectory(dirFile, { QStringLiteral("ro") });
    QVERIFY(dirMeta.has_value());
    QCOMPARE(dirMeta->name, QStringLiteral("Dosar Personalizat"));
    QCOMPARE(dirMeta->comment, QStringLiteral("Folder description"));
    QCOMPARE(dirMeta->icon, QStringLiteral("folder-custom"));
}

void ShellServicesTest::localDesktopOverride()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString localApps = temporary.filePath(QStringLiteral("local_apps"));
    const QString localShareApps = temporary.filePath(QStringLiteral("local_share/applications"));
    const QString systemApps = temporary.filePath(QStringLiteral("system/applications"));
    QVERIFY(QDir().mkpath(localApps));
    QVERIFY(QDir().mkpath(localShareApps));
    QVERIFY(QDir().mkpath(systemApps));

    // File in system
    QVERIFY(writeFile(systemApps + QStringLiteral("/app1.desktop"), desktopEntry(QStringLiteral("System App 1"))));
    // Overridden by ~/.local/share/applications
    QVERIFY(writeFile(localShareApps + QStringLiteral("/app1.desktop"), desktopEntry(QStringLiteral("Local Share App 1"))));

    // File in system
    QVERIFY(writeFile(systemApps + QStringLiteral("/app2.desktop"), desktopEntry(QStringLiteral("System App 2"))));
    // Overridden by ~/.local/applications
    QVERIFY(writeFile(localApps + QStringLiteral("/app2.desktop"), desktopEntry(QStringLiteral("Local App 2"))));

    // Precedence: localApps, localShareApps, systemApps
    ApplicationRegistry registry({ localApps, localShareApps, systemApps }, { QStringLiteral("BQS") });
    QCOMPARE(registry.applications().size(), 2);
    QCOMPARE(registry.findById(QStringLiteral("app1.desktop"))->name, QStringLiteral("Local Share App 1"));
    QCOMPARE(registry.findById(QStringLiteral("app2.desktop"))->name, QStringLiteral("Local App 2"));
}

void ShellServicesTest::desktopMenuSpec()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString menuDir = temporary.filePath(QStringLiteral("menus"));
    const QString dirDirs = temporary.filePath(QStringLiteral("desktop-directories"));
    QVERIFY(QDir().mkpath(menuDir));
    QVERIFY(QDir().mkpath(dirDirs));

    // Write directory entries
    QVERIFY(writeFile(dirDirs + QStringLiteral("/devtools.directory"), QStringLiteral(
        "[Desktop Entry]\nType=Directory\nName=Dev Tools\nIcon=applications-development\n"
    )));
    QVERIFY(writeFile(dirDirs + QStringLiteral("/games.directory"), QStringLiteral(
        "[Desktop Entry]\nType=Directory\nName=Awesome Games\nIcon=applications-games\n"
    )));

    // Write a .menu file
    const QString menuFile = menuDir + QStringLiteral("/applications.menu");
    const QString menuXml = QStringLiteral(
        "<!DOCTYPE Menu PUBLIC \"-//freedesktop//DTD Menu 1.0//EN\"\n"
        " \"http://www.freedesktop.org/standards/menu-spec/1.0/menu.dtd\">\n"
        "<Menu>\n"
        "  <Name>Applications</Name>\n"
        "  <DirectoryDir>%1</DirectoryDir>\n"
        "  <Menu>\n"
        "    <Name>Development</Name>\n"
        "    <Directory>devtools.directory</Directory>\n"
        "    <Include>\n"
        "      <Category>Development</Category>\n"
        "    </Include>\n"
        "  </Menu>\n"
        "  <Menu>\n"
        "    <Name>Games</Name>\n"
        "    <Directory>games.directory</Directory>\n"
        "    <Include>\n"
        "      <Category>Game</Category>\n"
        "    </Include>\n"
        "    <Exclude>\n"
        "      <Filename>boring-game.desktop</Filename>\n"
        "    </Exclude>\n"
        "  </Menu>\n"
        "  <Menu>\n"
        "    <Name>Unallocated</Name>\n"
        "    <OnlyUnallocated/>\n"
        "    <Include>\n"
        "      <All/>\n"
        "    </Include>\n"
        "  </Menu>\n"
        "</Menu>\n"
    ).arg(dirDirs);
    QVERIFY(writeFile(menuFile, menuXml));

    DesktopMenu menu;
    QVERIFY(menu.load(menuFile));

    ApplicationEntry devApp;
    devApp.id = QStringLiteral("ide.desktop");
    devApp.name = QStringLiteral("Qt Creator");
    devApp.categories = { QStringLiteral("Development"), QStringLiteral("IDE") };

    ApplicationEntry funGame;
    funGame.id = QStringLiteral("fun-game.desktop");
    funGame.name = QStringLiteral("Fun Game");
    funGame.categories = { QStringLiteral("Game") };

    ApplicationEntry boringGame;
    boringGame.id = QStringLiteral("boring-game.desktop");
    boringGame.name = QStringLiteral("Boring Game");
    boringGame.categories = { QStringLiteral("Game") };

    ApplicationEntry miscApp;
    miscApp.id = QStringLiteral("calculator.desktop");
    miscApp.name = QStringLiteral("Calculator");
    miscApp.categories = { QStringLiteral("Utility") };

    QList<ApplicationEntry> apps = { devApp, funGame, boringGame, miscApp };
    menu.resolve(apps);

    const auto &categories = menu.categories();
    QCOMPARE(categories.size(), 3);

    // Development menu
    const DesktopMenuCategory *devCat = menu.findCategory(QStringLiteral("Development"));
    QVERIFY(devCat);
    QCOMPARE(devCat->title, QStringLiteral("Dev Tools"));
    QCOMPARE(devCat->iconName, QStringLiteral("applications-development"));
    QVERIFY(devCat->appIds.contains(QStringLiteral("ide.desktop")));
    QCOMPARE(devCat->appIds.size(), 1);

    // Games menu: fun-game is included, boring-game was excluded
    const DesktopMenuCategory *gamesCat = menu.findCategory(QStringLiteral("Games"));
    QVERIFY(gamesCat);
    QCOMPARE(gamesCat->title, QStringLiteral("Awesome Games"));
    QVERIFY(gamesCat->appIds.contains(QStringLiteral("fun-game.desktop")));
    QVERIFY(!gamesCat->appIds.contains(QStringLiteral("boring-game.desktop")));

    // Unallocated menu (OnlyUnallocated):
    // ide and fun-game were matched by regular menus (allocated).
    // boring-game matched an <Include> in Games, so according to the spec Section 6:
    // "Note that an entry that is included in a menu but excluded again by a later <Exclude>
    // is still considered allocated (for the purposes of <OnlyUnallocated>)"
    // So only miscApp (calculator) remains unallocated!
    const DesktopMenuCategory *unallocCat = menu.findCategory(QStringLiteral("Unallocated"));
    QVERIFY(unallocCat);
    QVERIFY(unallocCat->appIds.contains(QStringLiteral("calculator.desktop")));
    QVERIFY(!unallocCat->appIds.contains(QStringLiteral("ide.desktop")));
    QVERIFY(!unallocCat->appIds.contains(QStringLiteral("fun-game.desktop")));
    QVERIFY(!unallocCat->appIds.contains(QStringLiteral("boring-game.desktop")));

    // Test MenuView dynamic categories integration
    MenuView menuView;
    menuView.setMenuCategories(categories);
    QList<MenuItem> items;
    for (int i = 0; i < apps.size(); ++i) {
        items.append(MenuItem::launcher(apps.at(i).name, QString(), i, apps.at(i).categories,
                                        {}, {}, apps.at(i).id));
    }
    menuView.setLauncherItems(items);
}

void ShellServicesTest::dynamicMenuViewCategories()
{
    MenuView menu;
    QList<MenuItem> items = {
        MenuItem::launcher(QStringLiteral("SDR Radio"), QStringLiteral("Ham radio software"), 100,
                           { QStringLiteral("HamRadio") }, {}, {}, QStringLiteral("sdr.desktop")),
        MenuItem::launcher(QStringLiteral("Calculator"), QStringLiteral("Math tool"), 101,
                           { QStringLiteral("Utility") }, {}, {}, QStringLiteral("calc.desktop")),
        MenuItem::launcher(QStringLiteral("Physics Sim"), QStringLiteral("Simulation"), 102,
                           { QStringLiteral("Science") }, {}, {}, QStringLiteral("physics.desktop")),
        MenuItem::launcher(QStringLiteral("Misc Daemon"), QStringLiteral("No category tool"), 103,
                           {}, {}, {}, QStringLiteral("daemon.desktop")),
    };

    menu.setLauncherItems(items);
    menu.resize(menu.preferredSize());
    QVERIFY(!menu.backingImage(1.0).isNull());

    // Search for SDR Radio and trigger
    QSignalSpy launched(&menu, &MenuView::triggered);
    QKeyEvent search(QEvent::KeyPress, Qt::Key_S, Qt::NoModifier, QStringLiteral("s"));
    QVERIFY(menu.handleKey(&search));
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QVERIFY(menu.handleKey(&enter));
    QCOMPARE(launched.count(), 1);
    QCOMPARE(launched.first(), QVariantList({ 100 }));
}

void ShellServicesTest::toolbarDragFollowsCursor()
{
    bqs::deco::Decoration decoration(QApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    manager.setOutputSize(QSize(1024, 768));

    auto *parentSurface = new FakeShellSurface;
    parentSurface->setTitle(QStringLiteral("Main Window"));
    bqs::wm::Window *parent = manager.addWindow(parentSurface);
    parent->setPosition(QPoint(100, 100));
    parent->markPlaced();

    // Detached toolbar (transient, undecorated)
    auto *toolbarSurface = new FakeShellSurface;
    toolbarSurface->setTitle(QStringLiteral("Toolbar"));
    toolbarSurface->setParentShellSurface(parentSurface);
    toolbarSurface->setDecorated(false);
    bqs::wm::Window *toolbar = manager.addWindow(toolbarSurface);

    // Client requests move upon tear-off at cursor position (250, 150)
    const QPoint cursorPosition(250, 150);
    manager.pointerMove(cursorPosition);
    emit toolbarSurface->moveRequested();

    // Verify it is placed under the cursor, NOT centered on parent
    QVERIFY(toolbar->isPlaced());
    const QPoint initialPos = toolbar->position();
    QVERIFY(toolbar->clientRect().contains(cursorPosition));

    // Moving the cursor moves the toolbar
    const QPoint newCursor(300, 200);
    manager.pointerMove(newCursor);
    QCOMPARE(toolbar->position(), initialPos + QPoint(50, 50));

    // Calling updateForFrame / placePendingWindows must not reposition it to parent center
    manager.updateForFrame();
    QCOMPARE(toolbar->position(), initialPos + QPoint(50, 50));

    manager.pointerRelease(newCursor, Qt::LeftButton);

    // Also test fallback placement when client does not send moveRequested
    auto *fallbackSurface = new FakeShellSurface;
    fallbackSurface->setTitle(QStringLiteral("Fallback Toolbar"));
    fallbackSurface->setParentShellSurface(parentSurface);
    fallbackSurface->setDecorated(false);
    bqs::wm::Window *fallbackToolbar = manager.addWindow(fallbackSurface);

    const QPoint hoverPos(400, 300);
    manager.pointerMove(hoverPos);
    manager.updateForFrame();

    QVERIFY(fallbackToolbar->isPlaced());
    QVERIFY(fallbackToolbar->clientRect().contains(hoverPos));
    QVERIFY(fallbackToolbar->position() != QPoint(21, 46));
}

void ShellServicesTest::launcherScrollbarInteraction()
{
    MenuView menu;
    QList<MenuItem> items;
    for (int i = 0; i < 50; ++i) {
        items.append(MenuItem::launcher(QStringLiteral("App %1").arg(i), QStringLiteral("Description"), i,
                                        { QStringLiteral("Utility") }, {}, {},
                                        QStringLiteral("app%1.desktop").arg(i)));
    }
    menu.setLauncherItems(items);
    menu.resize(menu.preferredSize());
    QVERIFY(!menu.backingImage(1.0).isNull());

    // Scroll down with wheel using local coordinates, then back up
    QVERIFY(menu.scroll(-120, QPoint(300, 200)));
    QVERIFY(menu.scroll(120, QPoint(300, 200)));
}

void ShellServicesTest::trayLayoutAnchoring()
{
    auto makeWidget = [](const QSize &size) {
        auto *w = new QWidget;
        w->setFixedSize(size);
        return w;
    };

    // --- Example 1 ---
    // 3 custom widgets fit on row 0: SM(20), AV(20), CL(20). Total row width = 60.
    // DN(20) wraps to row 1, followed by flow icons I1..I6.
    {
        QWidget container;
        auto *layout = new TrayLayout(&container);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);

        auto *sm = makeWidget(QSize(20, 20));
        auto *av = makeWidget(QSize(20, 20));
        auto *dn = makeWidget(QSize(20, 20));
        auto *cl = makeWidget(QSize(20, 20));

        layout->addWidget(sm, TrayLayout::Anchor::TopLeft, 0);
        layout->addWidget(av, TrayLayout::Anchor::TopLeft, 1);
        layout->addWidget(dn, TrayLayout::Anchor::TopLeft, 2);
        layout->addWidget(cl, TrayLayout::Anchor::TopRight, 0);

        QList<QWidget *> icons;
        for (int i = 0; i < 6; ++i) {
            auto *icon = makeWidget(QSize(20, 20));
            icons.append(icon);
            layout->addWidget(icon, TrayLayout::Anchor::Flow, i);
        }

        container.resize(60, 80);
        layout->setGeometry(QRect(0, 0, 60, 80));

        // Row 0: | SM | AV | CL |
        QCOMPARE(sm->geometry(), QRect(0, 0, 20, 20));
        QCOMPARE(av->geometry(), QRect(20, 0, 20, 20));
        QCOMPARE(cl->geometry(), QRect(40, 0, 20, 20));

        // Row 1: | DN | I1 | I2 |
        QCOMPARE(dn->geometry(), QRect(0, 20, 20, 20));
        QCOMPARE(icons[0]->geometry(), QRect(20, 20, 20, 20));
        QCOMPARE(icons[1]->geometry(), QRect(40, 20, 20, 20));

        // Row 2: | I3 | I4 | I5 |
        QCOMPARE(icons[2]->geometry(), QRect(0, 40, 20, 20));
        QCOMPARE(icons[3]->geometry(), QRect(20, 40, 20, 20));
        QCOMPARE(icons[4]->geometry(), QRect(40, 40, 20, 20));

        // Row 3: | I6 |
        QCOMPARE(icons[5]->geometry(), QRect(0, 60, 20, 20));

        QCOMPARE(layout->heightForWidth(60), 80);
    }

    // --- Example 2 ---
    // All 4 custom widgets fit on row 0 and also 2 notification icons.
    // Row 0: | SM | AV | DN | I1 | I2 | CL |
    // Row 1: | I3 | I4 | I5 | I6 |
    // Total row width = 120 (6 * 20)
    {
        QWidget container;
        auto *layout = new TrayLayout(&container);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);

        auto *sm = makeWidget(QSize(20, 20));
        auto *av = makeWidget(QSize(20, 20));
        auto *dn = makeWidget(QSize(20, 20));
        auto *cl = makeWidget(QSize(20, 20));

        layout->addWidget(sm, TrayLayout::Anchor::TopLeft, 0);
        layout->addWidget(av, TrayLayout::Anchor::TopLeft, 1);
        layout->addWidget(dn, TrayLayout::Anchor::TopLeft, 2);
        layout->addWidget(cl, TrayLayout::Anchor::TopRight, 0);

        QList<QWidget *> icons;
        for (int i = 0; i < 6; ++i) {
            auto *icon = makeWidget(QSize(20, 20));
            icons.append(icon);
            layout->addWidget(icon, TrayLayout::Anchor::Flow, i);
        }

        container.resize(120, 40);
        layout->setGeometry(QRect(0, 0, 120, 40));

        // Row 0: | SM | AV | DN | I1 | I2 | CL |
        QCOMPARE(sm->geometry(), QRect(0, 0, 20, 20));
        QCOMPARE(av->geometry(), QRect(20, 0, 20, 20));
        QCOMPARE(dn->geometry(), QRect(40, 0, 20, 20));
        QCOMPARE(icons[0]->geometry(), QRect(60, 0, 20, 20));
        QCOMPARE(icons[1]->geometry(), QRect(80, 0, 20, 20));
        QCOMPARE(cl->geometry(), QRect(100, 0, 20, 20));

        // Row 1: | I3 | I4 | I5 | I6 |
        QCOMPARE(icons[2]->geometry(), QRect(0, 20, 20, 20));
        QCOMPARE(icons[3]->geometry(), QRect(20, 20, 20, 20));
        QCOMPARE(icons[4]->geometry(), QRect(40, 20, 20, 20));
        QCOMPARE(icons[5]->geometry(), QRect(60, 20, 20, 20));

        QCOMPARE(layout->heightForWidth(120), 40);
    }

    // --- Example 3 ---
    // First widget width is two times notification icons (SM is 40x20).
    // Row 0: |   SM    | AV | DN | CL | (width 40 + 20 + 20 + 20 = 100)
    // Row 1: | I1 | I2 | I3 | I4 | I5 | (5 * 20 = 100)
    // Row 2: | I6 |
    {
        QWidget container;
        auto *layout = new TrayLayout(&container);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);

        auto *sm = makeWidget(QSize(40, 20));
        auto *av = makeWidget(QSize(20, 20));
        auto *dn = makeWidget(QSize(20, 20));
        auto *cl = makeWidget(QSize(20, 20));

        layout->addWidget(sm, TrayLayout::Anchor::TopLeft, 0);
        layout->addWidget(av, TrayLayout::Anchor::TopLeft, 1);
        layout->addWidget(dn, TrayLayout::Anchor::TopLeft, 2);
        layout->addWidget(cl, TrayLayout::Anchor::TopRight, 0);

        QList<QWidget *> icons;
        for (int i = 0; i < 6; ++i) {
            auto *icon = makeWidget(QSize(20, 20));
            icons.append(icon);
            layout->addWidget(icon, TrayLayout::Anchor::Flow, i);
        }

        container.resize(100, 60);
        layout->setGeometry(QRect(0, 0, 100, 60));

        // Row 0: |   SM    | AV | DN | CL |
        QCOMPARE(sm->geometry(), QRect(0, 0, 40, 20));
        QCOMPARE(av->geometry(), QRect(40, 0, 20, 20));
        QCOMPARE(dn->geometry(), QRect(60, 0, 20, 20));
        QCOMPARE(cl->geometry(), QRect(80, 0, 20, 20));

        // Row 1: | I1 | I2 | I3 | I4 | I5 |
        QCOMPARE(icons[0]->geometry(), QRect(0, 20, 20, 20));
        QCOMPARE(icons[1]->geometry(), QRect(20, 20, 20, 20));
        QCOMPARE(icons[2]->geometry(), QRect(40, 20, 20, 20));
        QCOMPARE(icons[3]->geometry(), QRect(60, 20, 20, 20));
        QCOMPARE(icons[4]->geometry(), QRect(80, 20, 20, 20));

        // Row 2: | I6 |
        QCOMPARE(icons[5]->geometry(), QRect(0, 40, 20, 20));

        QCOMPARE(layout->heightForWidth(100), 60);
    }
}

void ShellServicesTest::deskbarKnobbleResize()
{
    Deskbar deskbar(nullptr);
    deskbar.resize(136, 600);

    auto *tray = deskbar.findChild<TrayWidget *>();
    QVERIFY(tray);

    // Grip geometry checks
    QVERIFY(tray->isGripPosition(QPoint(2, 5)));
    QVERIFY(tray->isGripPosition(QPoint(10, 5)));
    QVERIFY(!tray->isGripPosition(QPoint(25, 5)));

    // Hover cursor
    QMouseEvent hoverGrip(QEvent::MouseMove, QPointF(5, 10), QPointF(890, 34), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(tray, &hoverGrip);
    QCOMPARE(tray->cursor().shape(), Qt::SizeHorCursor);

    QMouseEvent hoverBody(QEvent::MouseMove, QPointF(50, 10), QPointF(935, 34), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(tray, &hoverBody);
    QCOMPARE(tray->cursor().shape(), Qt::ArrowCursor);

    // Drag resize
    QCOMPARE(deskbar.preferredWidth(), Deskbar::kDeskbarMinWidth);
    QCOMPARE(deskbar.width(), Deskbar::kDeskbarMinWidth);

    // Left click on grip to start resize
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(5, 10), QPointF(890, 34), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(tray, &press);
    QVERIFY(tray->isResizing());
    QCOMPARE(tray->cursor().shape(), Qt::SizeHorCursor);

    // Drag left by 50px (global X 890 -> 840)
    QSignalSpy widthSpy(&deskbar, &Deskbar::widthChanged);
    QMouseEvent dragLeft(QEvent::MouseMove, QPointF(-45, 10), QPointF(840, 34), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(tray, &dragLeft);
    QCOMPARE(widthSpy.size(), 1);
    QCOMPARE(widthSpy.takeFirst().at(0).toInt(), 186);
    QCOMPARE(deskbar.preferredWidth(), 186);
    QCOMPARE(deskbar.width(), 186);

    // Drag right past min width (global X 890 -> 950)
    QMouseEvent dragRight(QEvent::MouseMove, QPointF(65, 10), QPointF(950, 34), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(tray, &dragRight);
    QCOMPARE(deskbar.preferredWidth(), Deskbar::kDeskbarMinWidth);
    QCOMPARE(deskbar.width(), Deskbar::kDeskbarMinWidth);

    // Max width limit
    deskbar.setMaxWidth(300);
    QCOMPARE(deskbar.maxWidth(), 300);
    QMouseEvent dragFarLeft(QEvent::MouseMove, QPointF(-385, 10), QPointF(500, 34), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(tray, &dragFarLeft);
    QCOMPARE(deskbar.preferredWidth(), 300);
    QCOMPARE(deskbar.width(), 300);

    // Dynamic shrink when max width reduced below current width
    deskbar.setMaxWidth(200);
    QCOMPARE(deskbar.preferredWidth(), 200);
    QCOMPARE(deskbar.width(), 200);

    // Release mouse
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(5, 10), QPointF(500, 34), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(tray, &release);
    QVERIFY(!tray->isResizing());
}

void ShellServicesTest::systemMonitorMetricsParsing()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString statFile = tempDir.filePath(QStringLiteral("stat"));
    const QString meminfoFile = tempDir.filePath(QStringLiteral("meminfo"));
    const QString wildcatFile = tempDir.filePath(QStringLiteral("wildcat_state"));
    const QString drmVramFile = tempDir.filePath(QStringLiteral("mem_info_vram_used"));
    const QString drmTotalFile = tempDir.filePath(QStringLiteral("mem_info_vram_total"));

    // Write initial stat
    {
        QFile f(statFile);
        const bool ok = f.open(QIODevice::WriteOnly | QIODevice::Text);
        QVERIFY(ok);
        f.write("cpu  100 0 50 850 0 0 0 0\n");
    }

    // Write meminfo
    {
        QFile f(meminfoFile);
        const bool ok = f.open(QIODevice::WriteOnly | QIODevice::Text);
        QVERIFY(ok);
        f.write("MemTotal:        8000000 kB\n"
                "MemFree:         2000000 kB\n"
                "MemAvailable:    6000000 kB\n"
                "Buffers:          200000 kB\n"
                "Cached:          1800000 kB\n");
    }

    // Write wildcat_state
    {
        QFile f(wildcatFile);
        const bool ok = f.open(QIODevice::WriteOnly | QIODevice::Text);
        QVERIFY(ok);
        f.write("fastclear      off armed=0 retired=0 outstanding=0 owner=(nil)\n"
                "tex_blocks        32768 total, 24576 free, 120 allocs, peak 5000;\n");
    }

    SystemMonitorApplet monitor;
    monitor.setProcPaths(statFile, meminfoFile, wildcatFile);

    // Initial CPU sample establishes baseline
    QCOMPARE(monitor.metrics().cpuUsage, 0.0);

    // RAM: Total 8000000 kB = 8,192,000,000 bytes, Used = 2000000 kB = 2,048,000,000 bytes (25%)
    QCOMPARE(monitor.metrics().ramTotalBytes, 8000000ULL * 1024ULL);
    QCOMPARE(monitor.metrics().ramUsedBytes, 2000000ULL * 1024ULL);
    QCOMPARE(monitor.metrics().ramUsage, 0.25);

    // GPU: Total 32768 blocks * 2048 = 67,108,864 bytes.
    // Free 24576 blocks -> Used = 8192 blocks (25%)
    QVERIFY(monitor.metrics().hasGpuMem);
    QCOMPARE(monitor.metrics().gpuMemTotalBytes, 32768ULL * 2048ULL);
    QCOMPARE(monitor.metrics().gpuMemUsedBytes, 8192ULL * 2048ULL);
    QCOMPARE(monitor.metrics().gpuMemUsage, 0.25);

    // Verify ToolTip content
    QVERIFY(monitor.toolTip().contains(QStringLiteral("RAM: 1.9 GiB / 7.6 GiB (25%)")));
    QVERIFY(monitor.toolTip().contains(QStringLiteral("GPU Mem: 16.0 MiB / 64.0 MiB (25%)")));

    // Advance CPU time: Delta total = 100, Delta busy = 50 -> 50% CPU
    {
        QFile f(statFile);
        const bool ok = f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate);
        QVERIFY(ok);
        f.write("cpu  130 0 70 900 0 0 0 0\n");
    }
    monitor.sampleMetrics();
    QCOMPARE(monitor.metrics().cpuUsage, 0.5);
    QVERIFY(monitor.toolTip().contains(QStringLiteral("CPU: 50%")));

    // Now test DRM sysfs fallback (directory containing mem_info_vram_used and mem_info_vram_total)
    {
        QFile uf(drmVramFile);
        const bool okU = uf.open(QIODevice::WriteOnly);
        QVERIFY(okU);
        uf.write("1073741824\n"); // 1 GiB
        QFile tf(drmTotalFile);
        const bool okT = tf.open(QIODevice::WriteOnly);
        QVERIFY(okT);
        tf.write("2147483648\n"); // 2 GiB
    }
    monitor.setProcPaths(statFile, meminfoFile, tempDir.path());
    QVERIFY(monitor.metrics().hasGpuMem);
    QCOMPARE(monitor.metrics().gpuMemUsage, 0.5);
    QCOMPARE(monitor.metrics().gpuMemUsedBytes, 1073741824ULL);
    QCOMPARE(monitor.metrics().gpuMemTotalBytes, 2147483648ULL);
}

void ShellServicesTest::systemMonitorVisualRendering()
{
    SystemMonitorApplet monitor;
    monitor.resize(28, 20);

    SystemMetrics m;
    m.cpuUsage = 0.5;
    m.gpuMemUsage = 0.25;
    m.ramUsage = 0.75;
    m.hasGpuMem = true;
    monitor.setMetrics(m);

    QImage img(monitor.size(), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    monitor.render(&p);
    p.end();

    QVERIFY(!img.isNull());
    QCOMPARE(img.size(), QSize(28, 20));

    // Verify dark navy background is present: rgb(54, 54, 81)
    const QColor bg(54, 54, 81);
    bool foundBg = false;
    bool foundCpuBlue = false;
    bool foundGpuLilac = false;
    bool foundRamGreen = false;

    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            if (c == bg)
                foundBg = true;
            else if (c == QColor(115, 115, 245))
                foundCpuBlue = true;
            else if (c == QColor(171, 130, 194))
                foundGpuLilac = true;
            else if (c == QColor(80, 200, 120))
                foundRamGreen = true;
        }
    }

    QVERIFY(foundBg);
    QVERIFY(foundCpuBlue);
    QVERIFY(foundGpuLilac);
    QVERIFY(foundRamGreen);
}

void ShellServicesTest::systemMonitorOptionsMenuAndDetailedToolTip()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString statFile = tempDir.filePath(QStringLiteral("stat"));
    const QString meminfoFile = tempDir.filePath(QStringLiteral("meminfo"));
    const QString wildcatFile = tempDir.filePath(QStringLiteral("wildcat_state"));

    {
        QFile f(statFile);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
        f.write("cpu  100 0 50 850 0 0 0 0\n"
                "cpu0 50 0 25 425 0 0 0 0\n"
                "cpu1 50 0 25 425 0 0 0 0\n");
    }
    {
        QFile f(meminfoFile);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
        f.write("MemTotal:        8000000 kB\n"
                "MemFree:         2000000 kB\n"
                "MemAvailable:    6000000 kB\n"
                "Buffers:          200000 kB\n"
                "Cached:          1800000 kB\n"
                "SwapTotal:       2000000 kB\n"
                "SwapFree:        1000000 kB\n");
    }
    {
        QFile f(wildcatFile);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
        f.write("fastclear      off armed=0 retired=0 outstanding=0 owner=(nil)\n"
                "tex_blocks        32768 total, 24576 free, 120 allocs, peak 5000;\n");
    }

    SystemMonitorApplet monitor;
    monitor.setProcPaths(statFile, meminfoFile, wildcatFile);

    // Initial check: default interval is 1000ms
    QCOMPARE(monitor.updateInterval(), 1000);

    // Check menu items
    const QList<MenuItem> items = monitor.buildMenuItems();
    QVERIFY(!items.isEmpty());
    QCOMPARE(items.at(0).label, QStringLiteral("Refresh Now"));
    QCOMPARE(items.at(0).id, int(SystemMonitorApplet::ActionRefreshNow));
    QVERIFY(items.at(1).separator);

    // Find interval items
    bool found250 = false;
    bool found500 = false;
    bool found1000 = false;
    for (const MenuItem &item : items) {
        if (item.id == 250) {
            found250 = true;
            QVERIFY(!item.checked);
        } else if (item.id == 500) {
            found500 = true;
            QVERIFY(!item.checked);
        } else if (item.id == 1000) {
            found1000 = true;
            QVERIFY(item.checked);
        }
    }
    QVERIFY(found250 && found500 && found1000);

    // Trigger interval change to 500ms
    QSignalSpy intervalSpy(&monitor, &SystemMonitorApplet::updateIntervalChanged);
    monitor.handleMenuItemTriggered(SystemMonitorApplet::Interval500ms);
    QCOMPARE(monitor.updateInterval(), 500);
    QCOMPARE(intervalSpy.size(), 1);
    QCOMPARE(intervalSpy.takeFirst().at(0).toInt(), 500);

    // Rebuild menu items and verify 500ms is now checked
    const QList<MenuItem> updatedItems = monitor.buildMenuItems();
    for (const MenuItem &item : updatedItems) {
        if (item.id == 500)
            QVERIFY(item.checked);
        else if (item.id == 1000)
            QVERIFY(!item.checked);
    }

    // Advance CPU time: Delta total = 100, Delta busy = 50 (user 30, sys 20)
    {
        QFile f(statFile);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate));
        f.write("cpu  130 0 70 900 0 0 0 0\n"
                "cpu0 65 0 35 450 0 0 0 0\n"
                "cpu1 65 0 35 450 0 0 0 0\n");
    }
    monitor.sampleMetrics();

    // Verify detailed tooltip contents
    QCOMPARE(monitor.toolTipTitle(), QStringLiteral("System Monitor"));
    const QString detailed = monitor.toolTipDetailedText();
    QVERIFY(detailed.contains(QStringLiteral("CPU: 50%")));
    QVERIFY(detailed.contains(QStringLiteral("2 cores")));
    QVERIFY(detailed.contains(QStringLiteral("User: 30%")));
    QVERIFY(detailed.contains(QStringLiteral("System: 20%")));
    QVERIFY(detailed.contains(QStringLiteral("RAM: 1.9 GiB / 7.6 GiB (25%)")));
    QVERIFY(detailed.contains(QStringLiteral("Free: 5.7 GiB")));
    QVERIFY(detailed.contains(QStringLiteral("Swap: 976.6 MiB / 1.9 GiB (50%)")));
    QVERIFY(detailed.contains(QStringLiteral("GPU: 16.0 MiB / 64.0 MiB (25%)")));
    QVERIFY(detailed.contains(QStringLiteral("XVR-1200 (120 allocs, peak 5000)")));
    QVERIFY(detailed.contains(QStringLiteral("Update interval: 500 ms")));

    // Test mouse events and signal emissions
    QSignalSpy menuSpy(&monitor, &SystemMonitorApplet::menuRequested);
    QSignalSpy tipSpy(&monitor, &SystemMonitorApplet::toolTipRequested);
    QSignalSpy hideSpy(&monitor, &SystemMonitorApplet::toolTipHidden);

    // Mouse move emits toolTipRequested
    QMouseEvent moveEv(QEvent::MouseMove, QPointF(5, 5), QPointF(5, 5), QPointF(100, 100),
                       Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&monitor, &moveEv);
    QCOMPARE(tipSpy.size(), 1);
    QCOMPARE(tipSpy.takeFirst().at(0).toPoint(), QPoint(100, 100));

    // Leave emits toolTipHidden
    QEvent leaveEv(QEvent::Leave);
    QCoreApplication::sendEvent(&monitor, &leaveEv);
    QCOMPARE(hideSpy.size(), 1);

    // Right-click release emits menuRequested
    QMouseEvent pressEv(QEvent::MouseButtonPress, QPointF(5, 5), QPointF(5, 5), QPointF(100, 100),
                        Qt::RightButton, Qt::RightButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&monitor, &pressEv);
    QMouseEvent releaseEv(QEvent::MouseButtonRelease, QPointF(5, 5), QPointF(5, 5), QPointF(100, 100),
                          Qt::RightButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&monitor, &releaseEv);
    QCOMPARE(menuSpy.size(), 1);
    QCOMPARE(menuSpy.takeFirst().at(0).toPoint(), QPoint(100, 100));

    // Test QSettings persistence
    const QString customIniPath = tempDir.filePath(QStringLiteral("custom_settings.ini"));
    QSettings customSettings(customIniPath, QSettings::IniFormat);
    customSettings.setValue(QStringLiteral("SystemMonitor/UpdateInterval"), 250);

    SystemMonitorApplet customMonitor;
    customMonitor.setSettings(&customSettings);
    QCOMPARE(customMonitor.updateInterval(), 250);

    // Changing it through customMonitor persists back to customSettings
    customMonitor.setUpdateInterval(2000);
    QCOMPARE(customSettings.value(QStringLiteral("SystemMonitor/UpdateInterval")).toInt(), 2000);

    // Creating another monitor with the same settings file loads 2000ms
    SystemMonitorApplet reloadedMonitor;
    reloadedMonitor.setSettings(&customSettings);
    QCOMPARE(reloadedMonitor.updateInterval(), 2000);
}

void ShellServicesTest::appletFullscreenPauseResume()
{
    Deskbar deskbar(nullptr);
    deskbar.resize(136, 600);

    SystemMonitorApplet *sysMon = deskbar.systemMonitor();
    ClockApplet *clock = deskbar.clock();

    QVERIFY(sysMon != nullptr);
    QVERIFY(clock != nullptr);

    QVERIFY(!deskbar.isPaused());
    QVERIFY(!sysMon->isPaused());
    QVERIFY(!clock->isPaused());

    // Pause deskbar
    deskbar.setPaused(true);
    QVERIFY(deskbar.isPaused());
    QVERIFY(sysMon->isPaused());
    QVERIFY(clock->isPaused());

    // Resume deskbar
    deskbar.setPaused(false);
    QVERIFY(!deskbar.isPaused());
    QVERIFY(!sysMon->isPaused());
    QVERIFY(!clock->isPaused());
}

void ShellServicesTest::windowManagerFullscreenSignal()
{
    bqs::deco::Decoration decoration(QApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    manager.setOutputSize(QSize(1024, 768));

    QVERIFY(!manager.hasFullscreenWindow());

    auto *surface = new FakeShellSurface;
    bqs::wm::Window *window = manager.addWindow(surface);
    QVERIFY(window != nullptr);

    QSignalSpy fullscreenSpy(&manager, &bqs::wm::WindowManager::fullscreenChanged);

    // Request fullscreen
    surface->requestFullscreen(true);
    QCOMPARE(fullscreenSpy.size(), 1);
    QCOMPARE(fullscreenSpy.takeFirst().at(0).toBool(), true);
    QVERIFY(manager.hasFullscreenWindow());
    QVERIFY(window->isFullscreen());

    // The 320x200 surface is smaller than the output: centred on it, and
    // input maps to where it is shown.
    QCOMPARE(window->clientRect(), QRect(0, 0, 1024, 768));
    QCOMPARE(window->presentationRect(), QRect(352, 284, 320, 200));
    QCOMPARE(window->surfaceOrigin(), QPoint(352, 284));
    QCOMPARE(window->view()->windowPosition(), QPoint(352, 284));
    QCOMPARE(window->view()->mapToSurface(QPoint(362, 294)), QPoint(10, 10));

    // Leave fullscreen
    surface->requestFullscreen(false);
    QCOMPARE(fullscreenSpy.size(), 1);
    QCOMPARE(fullscreenSpy.takeFirst().at(0).toBool(), false);
    QVERIFY(!manager.hasFullscreenWindow());
    QVERIFY(!window->isFullscreen());
    QCOMPARE(window->view()->windowPosition(), window->position());
    QCOMPARE(window->presentationRect().topLeft(), window->position());

    // Enter fullscreen again, then minimize
    surface->requestFullscreen(true);
    QCOMPARE(fullscreenSpy.size(), 1);
    QCOMPARE(fullscreenSpy.takeFirst().at(0).toBool(), true);
    QVERIFY(manager.hasFullscreenWindow());

    surface->requestMinimize();
    QCOMPARE(fullscreenSpy.size(), 1);
    QCOMPARE(fullscreenSpy.takeFirst().at(0).toBool(), false);
    QVERIFY(!manager.hasFullscreenWindow());

    // Restore from minimize
    manager.activate(window);
    QCOMPARE(fullscreenSpy.size(), 1);
    QCOMPARE(fullscreenSpy.takeFirst().at(0).toBool(), true);
    QVERIFY(manager.hasFullscreenWindow());

    // Unmap window
    surface->setMapped(false);
    QCOMPARE(fullscreenSpy.size(), 1);
    QCOMPARE(fullscreenSpy.takeFirst().at(0).toBool(), false);
    QVERIFY(!manager.hasFullscreenWindow());
}

void ShellServicesTest::audioBackendAndService()
{
    using namespace bqs::audio;
    auto *backend = new MockAudioBackend();
    AudioService service(backend);
    service.setOverdriveEnabled(false);

    // Initial state: empty
    QVERIFY(service.sinks().isEmpty());
    QVERIFY(service.sources().isEmpty());
    QVERIFY(service.streams().isEmpty());
    QVERIFY(!service.defaultSink().isValid());
    QVERIFY(!service.defaultSource().isValid());

    // Add sinks matching user's hardware
    AudioDevice sink1;
    sink1.index = 64;
    sink1.name = QStringLiteral("alsa_output.pci-0000_0d_00.6.analog-stereo");
    sink1.description = QStringLiteral("Ryzen HD Audio Controller stereo analogic");
    sink1.isSink = true;
    sink1.volume = 1.0;
    sink1.muted = false;
    sink1.isDefault = true;

    AudioDevice sink2;
    sink2.index = 78;
    sink2.name = QStringLiteral("alsa_output.pci-0000_01_00.1.hdmi-stereo-extra5");
    sink2.description = QStringLiteral("Ellesmere HDMI Audio");
    sink2.isSink = true;
    sink2.volume = 0.45;
    sink2.muted = false;
    sink2.isDefault = false;

    backend->addSink(sink1);
    backend->addSink(sink2);

    QCOMPARE(service.sinks().size(), 2);
    QCOMPARE(service.defaultSink().name, sink1.name);
    QCOMPARE(service.defaultSinkVolume(), 1.0);
    QVERIFY(!service.isDefaultSinkMuted());

    // Test volume stepping down
    service.stepDefaultSinkVolume(-0.05);
    QVERIFY(qAbs(service.defaultSinkVolume() - 0.95) < 0.001);

    // Test volume stepping up
    service.stepDefaultSinkVolume(0.05);
    QVERIFY(qAbs(service.defaultSinkVolume() - 1.0) < 0.001);

    // Without overdrive, stepping up above 1.0 remains clamped at 1.0
    service.stepDefaultSinkVolume(0.05);
    QVERIFY(qAbs(service.defaultSinkVolume() - 1.0) < 0.001);

    // Enable overdrive
    QSignalSpy overdriveSpy(&service, &AudioService::overdriveChanged);
    service.setOverdriveEnabled(true);
    QCOMPARE(overdriveSpy.size(), 1);
    QVERIFY(service.overdriveEnabled());

    // With overdrive, stepping up allows above 1.0 up to 1.5
    service.stepDefaultSinkVolume(0.05);
    QVERIFY(qAbs(service.defaultSinkVolume() - 1.05) < 0.001);

    // Test mute toggle
    service.toggleDefaultSinkMute();
    QVERIFY(service.isDefaultSinkMuted());

    // Stepping volume up while muted automatically unmutes
    service.stepDefaultSinkVolume(0.05);
    QVERIFY(!service.isDefaultSinkMuted());
    QVERIFY(qAbs(service.defaultSinkVolume() - 1.10) < 0.001);

    // Switch default sink
    service.setDefaultSink(sink2.name);
    QCOMPARE(service.defaultSink().name, sink2.name);
    QVERIFY(qAbs(service.defaultSinkVolume() - 0.45) < 0.001);

    // Add source
    AudioDevice src;
    src.index = 65;
    src.name = QStringLiteral("alsa_input.pci-0000_0d_00.6.analog-stereo");
    src.description = QStringLiteral("Ryzen HD Audio Controller stereo analogic");
    src.isSink = false;
    src.volume = 0.29;
    src.muted = false;
    src.isDefault = true;

    backend->addSource(src);
    QCOMPARE(service.sources().size(), 1);
    QCOMPARE(service.defaultSource().name, src.name);
    QCOMPARE(qRound(service.defaultSource().volume * 100), 29);

    // Add stream
    AudioStream stream;
    stream.index = 100;
    stream.name = QStringLiteral("playback");
    stream.appName = QStringLiteral("Firefox");
    stream.volume = 0.8;
    stream.muted = false;

    backend->addStream(stream);
    QCOMPARE(service.streams().size(), 1);
    QCOMPARE(service.streams().first().appName, QStringLiteral("Firefox"));

    service.setOverdriveEnabled(false);
}

void ShellServicesTest::audioIconRendering()
{
    using namespace bqs::shell;

    // Test speaker painting at various levels
    QImage img(32, 32, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);

    AudioIcon::paintSpeaker(&p, QRect(0, 0, 32, 32), 0.0, false, Qt::black);
    AudioIcon::paintSpeaker(&p, QRect(0, 0, 32, 32), 0.25, false, Qt::black);
    AudioIcon::paintSpeaker(&p, QRect(0, 0, 32, 32), 0.50, false, Qt::black);
    AudioIcon::paintSpeaker(&p, QRect(0, 0, 32, 32), 1.0, false, Qt::black);
    AudioIcon::paintSpeaker(&p, QRect(0, 0, 32, 32), 1.5, false, Qt::black);
    AudioIcon::paintSpeaker(&p, QRect(0, 0, 32, 32), 0.5, true, Qt::black);
    AudioIcon::paintMicrophone(&p, QRect(0, 0, 32, 32), false, Qt::black);
    AudioIcon::paintMicrophone(&p, QRect(0, 0, 32, 32), true, Qt::black);
    p.end();

    QIcon speaker = AudioIcon::speakerIcon(0.5, false, 20);
    QVERIFY(!speaker.isNull());
    QCOMPARE(speaker.pixmap(20, 20).size(), QSize(20, 20));

    QIcon speakerMuted = AudioIcon::speakerIcon(0.5, true, 20);
    QVERIFY(!speakerMuted.isNull());

    QIcon mic = AudioIcon::microphoneIcon(false, 20);
    QVERIFY(!mic.isNull());

    QIcon micMuted = AudioIcon::microphoneIcon(true, 20);
    QVERIFY(!micMuted.isNull());
}

void ShellServicesTest::audioAppletWheelMuteAndTray()
{
    using namespace bqs::audio;
    using namespace bqs::shell;

    auto *mockBackend = new MockAudioBackend();
    AudioDevice sink;
    sink.name = QStringLiteral("test-sink");
    sink.description = QStringLiteral("Test Speaker");
    sink.volume = 0.50;
    sink.muted = false;
    sink.isDefault = true;
    mockBackend->addSink(sink);

    AudioService service(mockBackend);
    AudioApplet applet(&service);
    applet.resize(applet.sizeHint());
    QCOMPARE(applet.sizeHint(), QSize(20, 20));

    // Verify initial volume in tooltip
    QVERIFY(applet.toolTipDetailedText().contains(QStringLiteral("50%")));
    QVERIFY(applet.toolTipDetailedText().contains(QStringLiteral("Test Speaker")));

    // Test mouse wheel event (roll up +120 -> +5%)
    QWheelEvent wheelUp(QPointF(10, 10), QPointF(10, 10), QPoint(), QPoint(0, 120),
                        Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(&applet, &wheelUp);
    QVERIFY(qAbs(service.defaultSinkVolume() - 0.55) < 0.001);
    QVERIFY(applet.toolTipDetailedText().contains(QStringLiteral("55%")));

    // Test mouse wheel event (roll down -120 -> -5%)
    QWheelEvent wheelDown(QPointF(10, 10), QPointF(10, 10), QPoint(), QPoint(0, -120),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(&applet, &wheelDown);
    QVERIFY(qAbs(service.defaultSinkVolume() - 0.50) < 0.001);

    // Test middle click toggles mute
    QMouseEvent midPress(QEvent::MouseButtonPress, QPointF(10, 10), QPointF(10, 10), QPointF(10, 10),
                         Qt::MiddleButton, Qt::MiddleButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&applet, &midPress);
    QMouseEvent midRelease(QEvent::MouseButtonRelease, QPointF(10, 10), QPointF(10, 10), QPointF(10, 10),
                           Qt::MiddleButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&applet, &midRelease);
    QVERIFY(service.isDefaultSinkMuted());
    QVERIFY(applet.toolTipDetailedText().contains(QStringLiteral("Muted")));

    // Test left click emits audioManagerRequested
    QSignalSpy managerSpy(&applet, &AudioApplet::audioManagerRequested);
    QMouseEvent leftPress(QEvent::MouseButtonPress, QPointF(10, 10), QPointF(10, 10), QPointF(10, 10),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&applet, &leftPress);
    QMouseEvent leftRelease(QEvent::MouseButtonRelease, QPointF(10, 10), QPointF(10, 10), QPointF(10, 10),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&applet, &leftRelease);
    QCOMPARE(managerSpy.size(), 1);

    // Test hover / leave tooltips
    QSignalSpy tipSpy(&applet, &AudioApplet::toolTipRequested);
    QSignalSpy hideSpy(&applet, &AudioApplet::toolTipHidden);

    QMouseEvent moveEv(QEvent::MouseMove, QPointF(5, 5), QPointF(5, 5), QPointF(100, 100),
                       Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&applet, &moveEv);
    QCOMPARE(tipSpy.size(), 1);
    QCOMPARE(tipSpy.takeFirst().at(3).toPoint(), QPoint(100, 100));

    QEvent leaveEv(QEvent::Leave);
    QCoreApplication::sendEvent(&applet, &leaveEv);
    QCOMPARE(hideSpy.size(), 1);

    // Test menu items and presets
    const QList<MenuItem> items = applet.buildMenuItems();
    bool foundMute = false;
    bool found75 = false;
    bool foundOverdrive = false;
    for (const MenuItem &it : items) {
        if (it.id == AudioApplet::ActionToggleMute)
            foundMute = true;
        if (it.id == AudioApplet::ActionVolume75)
            found75 = true;
        if (it.id == AudioApplet::ActionToggleOverdrive)
            foundOverdrive = true;
    }
    QVERIFY(foundMute && found75 && foundOverdrive);

    applet.handleMenuItemTriggered(AudioApplet::ActionVolume75);
    QVERIFY(qAbs(service.defaultSinkVolume() - 0.75) < 0.001);
    QVERIFY(!service.isDefaultSinkMuted()); // should be unmuted

    // Test Deskbar integration
    Deskbar deskbar(nullptr);
    QVERIFY(deskbar.audioApplet() != nullptr);
    QVERIFY(deskbar.trayWidget()->audioApplet() != nullptr);
}

void ShellServicesTest::audioManagerViewInteraction()
{
    using namespace bqs::audio;
    using namespace bqs::shell;

    auto *mockBackend = new MockAudioBackend();

    // Sinks matching screenshot
    AudioDevice sink1;
    sink1.name = QStringLiteral("ellesmere-hdmi");
    sink1.description = QStringLiteral("Ellesmere HDMI Audio");
    sink1.volume = 0.45;
    sink1.muted = false;
    sink1.isDefault = false;

    AudioDevice sink2;
    sink2.name = QStringLiteral("ryzen-analog");
    sink2.description = QStringLiteral("Ryzen HD Audio Controller");
    sink2.volume = 1.0;
    sink2.muted = false;
    sink2.isDefault = true;

    mockBackend->addSink(sink1);
    mockBackend->addSink(sink2);

    // Sources matching screenshot
    AudioDevice src1;
    src1.name = QStringLiteral("c270-webcam");
    src1.description = QStringLiteral("Webcam C270 Pro");
    src1.volume = 1.0;
    src1.muted = false;
    src1.isDefault = false;

    AudioDevice src2;
    src2.name = QStringLiteral("ryzen-mic");
    src2.description = QStringLiteral("Ryzen HD Audio Controller stereo analogic");
    src2.volume = 0.29;
    src2.muted = false;
    src2.isDefault = true;

    mockBackend->addSource(src1);
    mockBackend->addSource(src2);

    // Stream
    AudioStream st;
    st.index = 42;
    st.appName = QStringLiteral("Firefox");
    st.volume = 0.8;
    st.muted = false;
    mockBackend->addStream(st);

    AudioService service(mockBackend);
    service.setOverdriveEnabled(false);
    AudioManagerView view(&service);
    view.resize(view.sizeHint());
    QCOMPARE(view.sizeHint(), QSize(390, 490));

    // Verify radio buttons
    auto radios = view.findChildren<QRadioButton *>();
    QVERIFY(radios.size() >= 4);

    // Radio for default sink (ryzen-analog) should be checked
    QRadioButton *sink2Radio = nullptr;
    QRadioButton *sink1Radio = nullptr;
    for (QRadioButton *rb : radios) {
        if (rb->text().isEmpty() && rb->parentWidget()) {
            auto *label = rb->parentWidget()->findChild<QLabel *>();
            if (label && label->text() == sink2.description)
                sink2Radio = rb;
            else if (label && label->text() == sink1.description)
                sink1Radio = rb;
        }
    }
    QVERIFY(sink2Radio != nullptr);
    QVERIFY(sink1Radio != nullptr);
    QVERIFY(sink2Radio->isChecked());
    QVERIFY(!sink1Radio->isChecked());

    // Click sink1Radio to change default sink
    sink1Radio->click();
    QCOMPARE(service.defaultSink().name, sink1.name);

    // Verify sliders
    auto sliders = view.findChildren<QSlider *>();
    QVERIFY(sliders.size() >= 5); // 2 sinks + 2 sources + 1 app

    QSlider *sink1Slider = nullptr;
    for (QSlider *s : sliders) {
        if (s->parentWidget()) {
            auto *label = s->parentWidget()->findChild<QLabel *>();
            if (label && label->text() == sink1.description) {
                sink1Slider = s;
                break;
            }
        }
    }
    QVERIFY(sink1Slider != nullptr);

    // Test slider change
    sink1Slider->setValue(70);
    qreal sink1Vol = 0.0;
    for (const auto &s : service.sinks()) {
        if (s.name == sink1.name)
            sink1Vol = s.volume;
    }
    QVERIFY(qAbs(sink1Vol - 0.70) < 0.05);

    // Test mute toggle button
    QToolButton *sink1Mute = nullptr;
    for (QToolButton *b : view.findChildren<QToolButton *>()) {
        if (b->parentWidget()) {
            auto *label = b->parentWidget()->findChild<QLabel *>();
            if (label && label->text() == sink1.description) {
                sink1Mute = b;
                break;
            }
        }
    }
    QVERIFY(sink1Mute != nullptr);
    sink1Mute->click();
    bool sink1Muted = false;
    for (const auto &s : service.sinks()) {
        if (s.name == sink1.name)
            sink1Muted = s.muted;
    }
    QVERIFY(sink1Muted);

    // Test overdrive checkbox
    auto *overdriveCheck = view.findChild<QCheckBox *>();
    QVERIFY(overdriveCheck != nullptr);
    QVERIFY(!overdriveCheck->isChecked());
    QCOMPARE(sink1Slider->maximum(), 100);

    overdriveCheck->setChecked(true);
    QVERIFY(service.overdriveEnabled());
    QCOMPARE(sink1Slider->maximum(), 150);

    sink1Slider->setValue(135);
    for (const auto &s : service.sinks()) {
        if (s.name == sink1.name)
            sink1Vol = s.volume;
    }
    QVERIFY(qAbs(sink1Vol - 1.35) < 0.05);

    // Test Escape key closes view
    QSignalSpy closeSpy(&view, &AudioManagerView::closeRequested);
    QKeyEvent escEvent(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(&view, &escEvent);
    QCOMPARE(closeSpy.size(), 1);

    // Test close button click
    const auto buttons = view.findChildren<QPushButton *>();
    QPushButton *backBtn = nullptr;
    for (QPushButton *b : buttons) {
        if (b->text() == QStringLiteral("<")) {
            backBtn = b;
            break;
        }
    }
    QVERIFY(backBtn != nullptr);
    backBtn->click();
    QCOMPARE(closeSpy.size(), 2);
}

void ShellServicesTest::audioAppletFullscreenPause()
{
    using namespace bqs::shell;

    Deskbar deskbar(nullptr);
    AudioApplet *audio = deskbar.audioApplet();
    QVERIFY(audio != nullptr);
    QVERIFY(!audio->isPaused());

    deskbar.setPaused(true);
    QVERIFY(audio->isPaused());

    deskbar.setPaused(false);
    QVERIFY(!audio->isPaused());
}

void ShellServicesTest::popupMenuAlignmentAndSizing()
{
    using namespace bqs::shell;

    MenuView menu;
    const QFontMetrics metrics(menu.font());
    const int itemH = popupItemHeight(metrics);

    // 1. Plain menu without checkable items or icons
    menu.setItems({
        MenuItem::action(QStringLiteral("Item One"), 1),
        MenuItem::divider(),
        MenuItem::action(QStringLiteral("Item Two"), 2),
    });
    const QSize plainSize = menu.preferredSize();
    const int expectedPlainHeight = 2 * kPopupFrameWidth + 2 * itemH + kPopupSeparatorHeight;
    QCOMPARE(plainSize.height(), expectedPlainHeight);

    // 2. Menu with checkable items (SystemMonitorApplet)
    SystemMonitorApplet monitor;
    const QList<MenuItem> monitorItems = monitor.buildMenuItems();
    bool hasCheckable = false;
    for (const MenuItem &it : monitorItems) {
        if (it.checkable)
            hasCheckable = true;
    }
    QVERIFY(hasCheckable);

    menu.setItems(monitorItems);
    const QSize monitorMenuSize = menu.preferredSize();
    int separatorCount = 0;
    int actionCount = 0;
    for (const MenuItem &it : monitorItems) {
        if (it.separator)
            ++separatorCount;
        else
            ++actionCount;
    }
    const int expectedMonitorHeight = 2 * kPopupFrameWidth + actionCount * itemH + separatorCount * kPopupSeparatorHeight;
    QCOMPARE(monitorMenuSize.height(), expectedMonitorHeight);

    menu.resize(monitorMenuSize);
    const QImage &img = menu.backingImage(1.0);
    QCOMPARE(img.size(), monitorMenuSize);
    QVERIFY(!img.isNull());

    auto *mockBackend = new bqs::audio::MockAudioBackend;
    bqs::audio::AudioService service(mockBackend);
    AudioApplet audioApplet(&service);
    const QList<MenuItem> audioItems = audioApplet.buildMenuItems();
    bool hasAudioCheckable = false;
    for (const MenuItem &it : audioItems) {
        if (it.checkable)
            hasAudioCheckable = true;
    }
    QVERIFY(hasAudioCheckable);

    menu.setItems(audioItems);
    const QSize audioMenuSize = menu.preferredSize();
    int audioSeparators = 0;
    int audioActions = 0;
    for (const MenuItem &it : audioItems) {
        if (it.separator)
            ++audioSeparators;
        else
            ++audioActions;
    }
    const int expectedAudioHeight = 2 * kPopupFrameWidth + audioActions * itemH + audioSeparators * kPopupSeparatorHeight;
    QCOMPARE(audioMenuSize.height(), expectedAudioHeight);
    menu.resize(audioMenuSize);
    const QImage &audioImg = menu.backingImage(1.0);
    QCOMPARE(audioImg.size(), audioMenuSize);
    QVERIFY(!audioImg.isNull());
}

void ShellServicesTest::notificationServiceAndSpec()
{
    using namespace bqs::notifications;

    NotificationService service;
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    QSettings settings(tempDir.filePath(QStringLiteral("bqs.ini")), QSettings::IniFormat);
    service.setSettings(&settings);

    QCOMPARE(service.doNotDisturb(), false);
    service.setDoNotDisturb(true);
    QCOMPARE(service.doNotDisturb(), true);
    QCOMPARE(settings.value(QStringLiteral("Notifications/DoNotDisturb")).toBool(), true);
    service.setDoNotDisturb(false);
    QCOMPARE(service.doNotDisturb(), false);

    QString name, vendor, version, spec;
    service.GetServerInformation(name, vendor, version, spec);
    QCOMPARE(name, QStringLiteral("B.QS Notification Server"));
    QCOMPARE(vendor, QStringLiteral("B.QS"));
    QCOMPARE(version, QStringLiteral("1.0"));
    QCOMPARE(spec, QStringLiteral("1.2"));

    const QStringList caps = service.GetCapabilities();
    QVERIFY(caps.contains(QStringLiteral("body")));
    QVERIFY(caps.contains(QStringLiteral("actions")));
    QVERIFY(caps.contains(QStringLiteral("persistence")));

    DesktopNotification notif1;
    notif1.appName = QStringLiteral("Yakuake");
    notif1.summary = QStringLiteral("Bell in xvr-1200 : codex");
    notif1.body = QStringLiteral("Session Profile 1 finished");
    notif1.actions = { { QStringLiteral("show"), QStringLiteral("Show session") } };

    QSignalSpy addSpy(&service, &NotificationService::notificationAdded);
    const uint32_t id1 = service.postNotification(notif1);
    QVERIFY(id1 > 0);
    QCOMPARE(addSpy.count(), 1);
    QCOMPARE(service.count(), 1);
    QCOMPARE(service.unreadCount(), 1);
    QCOMPARE(service.notification(id1).appName, QStringLiteral("Yakuake"));
    QCOMPARE(service.notification(id1).actions.size(), 1);
    QCOMPARE(service.notification(id1).actions.first().text, QStringLiteral("Show session"));

    const QStringList dbusActions = {
        QStringLiteral("reply"), QStringLiteral("Reply"),
        QStringLiteral("archive"), QStringLiteral("Archive")
    };
    QVariantMap hints;
    hints.insert(QStringLiteral("urgency"), 2);
    const uint32_t id2 = service.Notify(QStringLiteral("Mail"), 0, QStringLiteral("mail-unread"),
                                        QStringLiteral("New Email"), QStringLiteral("2 new messages"),
                                        dbusActions, hints, 5000);
    QVERIFY(id2 > id1);
    QCOMPARE(service.count(), 2);
    QCOMPARE(service.unreadCount(), 2);

    DesktopNotification notif2 = service.notification(id2);
    QCOMPARE(notif2.urgency(), Urgency::Critical);
    QCOMPARE(notif2.actions.size(), 2);
    QCOMPARE(notif2.actions.at(1).key, QStringLiteral("archive"));

    QSignalSpy updateSpy(&service, &NotificationService::notificationUpdated);
    const uint32_t replacedId = service.Notify(QStringLiteral("Mail"), id2, QStringLiteral("mail-unread"),
                                              QStringLiteral("Updated Email"), QStringLiteral("3 new messages"),
                                              dbusActions, hints, 5000);
    QCOMPARE(replacedId, id2);
    QCOMPARE(updateSpy.count(), 1);
    QCOMPARE(service.count(), 2);
    QCOMPARE(service.notification(id2).summary, QStringLiteral("Updated Email"));

    QSignalSpy actionSpy(&service, &NotificationService::actionInvoked);
    QSignalSpy closeSpy(&service, &NotificationService::notificationClosed);
    service.invokeAction(id2, QStringLiteral("reply"));
    QCOMPARE(actionSpy.count(), 1);
    QCOMPARE(actionSpy.first().at(0).toUInt(), id2);
    QCOMPARE(actionSpy.first().at(1).toString(), QStringLiteral("reply"));
    QCOMPARE(closeSpy.count(), 1);
    QCOMPARE(service.count(), 1);

    service.closeNotification(id1, CloseReason::DismissedByUser);
    QCOMPARE(service.count(), 0);
    QCOMPARE(service.unreadCount(), 0);

    service.Notify(QStringLiteral("App1"), 0, {}, QStringLiteral("S1"), QStringLiteral("B1"), {}, {}, -1);
    service.Notify(QStringLiteral("App2"), 0, {}, QStringLiteral("S2"), QStringLiteral("B2"), {}, {}, -1);
    QCOMPARE(service.count(), 2);
    QSignalSpy clearSpy(&service, &NotificationService::notificationsCleared);
    service.clearAll();
    QCOMPARE(service.count(), 0);
    QCOMPARE(clearSpy.count(), 1);
}

void ShellServicesTest::notificationIconRendering()
{
    using namespace bqs::notifications;

    const QPixmap pxIdle = NotificationIcon::bellPixmap(false, 0.0, false, 20);
    QCOMPARE(pxIdle.size(), QSize(20, 20));
    QVERIFY(!pxIdle.isNull());

    const QPixmap pxUnread = NotificationIcon::bellPixmap(false, 0.0, true, 20);
    QCOMPARE(pxUnread.size(), QSize(20, 20));
    QVERIFY(!pxUnread.isNull());

    const QPixmap pxRinging = NotificationIcon::bellPixmap(false, 0.3, false, 20);
    QCOMPARE(pxRinging.size(), QSize(20, 20));
    QVERIFY(!pxRinging.isNull());

    const QPixmap pxDnd = NotificationIcon::bellPixmap(true, 0.0, false, 20);
    QCOMPARE(pxDnd.size(), QSize(20, 20));
    QVERIFY(!pxDnd.isNull());

    const QImage imgIdle = pxIdle.toImage();
    const QImage imgDnd = pxDnd.toImage();
    const QImage imgRinging = pxRinging.toImage();
    QVERIFY(imgIdle != imgDnd);
    QVERIFY(imgIdle != imgRinging);

    const QIcon icon = NotificationIcon::bellIcon(false, false, false, 20);
    QVERIFY(!icon.isNull());
}

void ShellServicesTest::notificationAppletAnimationAndTray()
{
    using namespace bqs::notifications;

    NotificationService service;
    DesktopNotificationApplet applet(&service);
    QCOMPARE(applet.sizeHint(), QSize(20, 20));
    QCOMPARE(applet.isRinging(), false);
    QCOMPARE(applet.toolTipTitle(), QStringLiteral("Notifications"));
    QCOMPARE(applet.toolTipDetailedText(), QStringLiteral("No unread notifications"));

    DesktopNotification notif;
    notif.appName = QStringLiteral("TestApp");
    notif.summary = QStringLiteral("Ping");
    service.postNotification(notif);

    QCOMPARE(applet.isRinging(), true);
    QVERIFY(applet.ringPhase() > 0.0);
    QCOMPARE(applet.toolTipDetailedText(), QStringLiteral("1 unread notification"));

    const QList<MenuItem> items = applet.buildMenuItems();
    bool foundDnd = false;
    bool foundClear = false;
    bool foundManager = false;
    for (const MenuItem &it : items) {
        if (it.label == QStringLiteral("Do not disturb")) {
            foundDnd = true;
            QVERIFY(it.checkable);
            QCOMPARE(it.checked, false);
        }
        if (it.label == QStringLiteral("Clear all notifications")) {
            foundClear = true;
            QVERIFY(it.enabled);
        }
        if (it.label == QStringLiteral("Notifications...")) {
            foundManager = true;
        }
    }
    QVERIFY(foundDnd);
    QVERIFY(foundClear);
    QVERIFY(foundManager);

    applet.handleMenuItemTriggered(DesktopNotificationApplet::ActionToggleDnd);
    QCOMPARE(service.doNotDisturb(), true);
    QCOMPARE(applet.isRinging(), false);
    QCOMPARE(applet.toolTipDetailedText(), QStringLiteral("Do not disturb (1 unread)"));

    service.postNotification(notif);
    QCOMPARE(applet.isRinging(), false);

    QMouseEvent midPress(QEvent::MouseButtonPress, QPointF(10, 10), QPointF(10, 10),
                         Qt::MiddleButton, Qt::MiddleButton, Qt::NoModifier);
    QMouseEvent midRelease(QEvent::MouseButtonRelease, QPointF(10, 10), QPointF(10, 10),
                           Qt::MiddleButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&applet, &midPress);
    QCoreApplication::sendEvent(&applet, &midRelease);
    QCOMPARE(service.doNotDisturb(), false);

    QSignalSpy mgrSpy(&applet, &DesktopNotificationApplet::notificationManagerRequested);
    QMouseEvent leftPress(QEvent::MouseButtonPress, QPointF(10, 10), QPointF(10, 10),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent leftRelease(QEvent::MouseButtonRelease, QPointF(10, 10), QPointF(10, 10),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&applet, &leftPress);
    QCoreApplication::sendEvent(&applet, &leftRelease);
    QCOMPARE(mgrSpy.count(), 1);

    TrayWidget tray(nullptr);
    QVERIFY(tray.notificationApplet() != nullptr);
    QCOMPARE(tray.notificationApplet()->parent(), &tray);
}

void ShellServicesTest::notificationManagerViewInteraction()
{
    using namespace bqs::notifications;

    NotificationService service;
    NotificationManagerView view(&service);
    QCOMPARE(view.sizeHint(), QSize(390, 490));

    QPushButton *closeBtn = nullptr;
    const auto buttons = view.findChildren<QPushButton *>();
    for (QPushButton *btn : buttons) {
        if (btn->text() == QStringLiteral("<")) {
            closeBtn = btn;
            break;
        }
    }
    QVERIFY(closeBtn != nullptr);
    QSignalSpy closeSpy(&view, &NotificationManagerView::closeRequested);
    closeBtn->click();
    QCOMPARE(closeSpy.count(), 1);

    QKeyEvent escEvent(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(&view, &escEvent);
    QCOMPARE(closeSpy.count(), 2);

    auto *dndCheck = view.findChild<QCheckBox *>();
    QVERIFY(dndCheck != nullptr);
    QCOMPARE(dndCheck->isChecked(), false);
    dndCheck->click();
    QCOMPARE(service.doNotDisturb(), true);

    DesktopNotification notif;
    notif.appName = QStringLiteral("Yakuake");
    notif.summary = QStringLiteral("Terminal completed");
    notif.body = QStringLiteral("Job finished in 2s");
    notif.actions = { { QStringLiteral("open"), QStringLiteral("Show session") } };
    service.postNotification(notif);

    view.refresh();
    const auto cards = view.findChildren<QWidget *>(QStringLiteral("notificationCard"));
    QCOMPARE(cards.size(), 1);

    bool foundAction = false;
    for (QPushButton *btn : cards.first()->findChildren<QPushButton *>()) {
        if (btn->text() == QStringLiteral("Show session")) {
            foundAction = true;
            QSignalSpy actionSpy(&service, &NotificationService::actionInvoked);
            btn->click();
            QCOMPARE(actionSpy.count(), 1);
            QCOMPARE(actionSpy.first().at(1).toString(), QStringLiteral("open"));
            break;
        }
    }
    QVERIFY(foundAction);
}

void ShellServicesTest::notificationDeskbarAndShellIntegration()
{
    bqs::deco::Decoration decoration(QApplication::font());
    bqs::wm::WindowManager wm(&decoration);
    Shell shell(&wm, QStringLiteral("wayland-0"));
    shell.setOutputSize(QSize(1024, 768));

    QVERIFY(shell.notificationManager() != nullptr);
    QCOMPARE(shell.notificationManager()->isVisible(), false);
    QVERIFY(shell.deskbar()->notificationApplet() != nullptr);

    shell.openNotificationManager(QPoint(800, 200));
    QCOMPARE(shell.notificationManager()->isVisible(), true);

    bool inLayers = false;
    for (const auto &layer : shell.layers()) {
        if (layer.widget == shell.notificationManager())
            inLayers = true;
    }
    QVERIFY(inLayers);

    shell.toggleNotificationManager(QPoint(800, 200));
    QCOMPARE(shell.notificationManager()->isVisible(), false);

    shell.openNotificationManager(QPoint(800, 200));
    QCOMPARE(shell.notificationManager()->isVisible(), true);
    shell.handleDesktopPress(QPoint(100, 100), Qt::LeftButton);
    QCOMPARE(shell.notificationManager()->isVisible(), false);

    shell.openNotificationManager(QPoint(800, 200));
    QCOMPARE(shell.notificationManager()->isVisible(), true);
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    shell.handleKeyPress(&esc);
    QCOMPARE(shell.notificationManager()->isVisible(), false);
}

QTEST_MAIN(ShellServicesTest)

#include "tst_shellservices.moc"
