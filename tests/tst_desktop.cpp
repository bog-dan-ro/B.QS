#include "shell/Desktop.hpp"
#include "apps/desktop/DesktopWindow.hpp"
#include "apps/desktop/DesktopBackend.hpp"
#include "settings/SettingsBus.hpp"
#include "shell/SettingsService.hpp"
#include "shell/Session.hpp"
#include "shell/Shell.hpp"
#include "shell/MenuView.hpp"
#include "decorations/BeDecoration.hpp"
#include "wm/ShellSurface.hpp"
#include "wm/Window.hpp"
#include "wm/WindowManager.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDBusConnection>
#include <QSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QWaylandCompositor>

using namespace bqs::shell;

namespace {
auto isolateDesktop(const QTemporaryDir &directory)
{
    const auto oldConfig = qgetenv("BQS_DESKTOP_SETTINGS_FILE");
    const auto oldDirectory = qgetenv("BQS_DESKTOP_DIRECTORY");
    qputenv("BQS_DESKTOP_SETTINGS_FILE", directory.filePath("settings.ini").toUtf8());
    qputenv("BQS_DESKTOP_DIRECTORY", directory.filePath("Desktop").toUtf8());
    return qScopeGuard([oldConfig, oldDirectory] {
        if (oldConfig.isNull()) qunsetenv("BQS_DESKTOP_SETTINGS_FILE");
        else qputenv("BQS_DESKTOP_SETTINGS_FILE", oldConfig);
        if (oldDirectory.isNull()) qunsetenv("BQS_DESKTOP_DIRECTORY");
        else qputenv("BQS_DESKTOP_DIRECTORY", oldDirectory);
    });
}

}

class TestSurface final : public bqs::wm::ShellSurface
{
public:
    explicit TestSurface(const QString &applicationId = {}) : m_applicationId(applicationId) { }
    QWaylandSurface *surface() const override { return nullptr; }
    QString title() const override { return QStringLiteral("Desktop test window"); }
    QString applicationId() const override { return m_applicationId; }
    QRect windowGeometry() const override { return {0, 0, 320, 200}; }
    void configure(const QSize &, bool, bool, bool, bool) override { }
    void requestClose() override { }

private:
    QString m_applicationId;
};

//! The Desktop preferences' view of B.QS, in memory.
class FakeDesktopBackend final : public bqs::preferences::DesktopBackend
{
public:
    bqs::settings::DesktopSettings current = bqs::settings::DesktopSettings::defaults();
    QList<bqs::settings::DesktopSettings> applied;

    bool isConnected() const override { return true; }
    bqs::settings::DesktopSettings settings() override { return current; }
    QString apply(const bqs::settings::DesktopSettings &settings) override
    {
        QString error;
        if (!settings.validate(&error))
            return error;
        applied.append(settings);
        current = settings;
        return {};
    }
    QSize screenSize() override { return {1600, 900}; }
};

class DesktopTest final : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        ShellWidget::disableBackingStoreBlits();
        // The user's Deskbar pins would add rows to every shell built here.
        qputenv("BQS_DESKBAR_SETTINGS_FILE", m_pins.filePath(QStringLiteral("deskbar.ini")).toUtf8());
    }
    void placementPersistenceAndFailure();
    void showDesktopAndRouting();
    void preferencesAreApplications();
    void desktopServiceOverBus();
    void desktopWindow();
    void wallpaperPackages();
private:
    QTemporaryDir m_pins;
};

void DesktopTest::placementPersistenceAndFailure()
{
    QTemporaryDir dir;
    const QString config = dir.filePath("desktop.ini");
    QImage source(4, 2, QImage::Format_RGBA8888);
    source.fill(Qt::red);
    QVERIFY(source.save(dir.filePath("image.png")));
    {
        // What a release with desktop icons saved.
        QSettings legacy(config, QSettings::IniFormat);
        legacy.setValue(QStringLiteral("icons"), true);
        legacy.setValue(QStringLiteral("iconLabelOutline"), true);
    }
    Desktop desktop(config, dir.filePath("Desktop"));
    auto options = desktop.options();
    options.color = Qt::blue;
    options.image = dir.filePath("image.png");
    QString error;
    QVERIFY2(desktop.apply(options, &error), qPrintable(error));
    // Saving drops the icon settings that no longer mean anything.
    QVERIFY(!QSettings(config, QSettings::IniFormat).contains(QStringLiteral("icons")));
    QVERIFY(!QSettings(config, QSettings::IniFormat).contains(QStringLiteral("iconLabelOutline")));
    auto image = desktop.backdrop({8, 8});
    QCOMPARE(image.format(), QImage::Format_RGBA8888_Premultiplied);
    QCOMPARE(image.pixelColor(0, 0), QColor(Qt::blue));
    QCOMPARE(image.pixelColor(2, 3), QColor(Qt::red));
    QCOMPARE(image.pixelColor(5, 4), QColor(Qt::red));
    QCOMPARE(image.pixelColor(6, 4), QColor(Qt::blue));
    options.placement = Desktop::Mode::Stretched;
    QVERIFY(desktop.apply(options, &error));
    image = desktop.backdrop({8, 8});
    QCOMPARE(image.pixelColor(0, 0), QColor(Qt::red));
    QCOMPARE(image.pixelColor(7, 7), QColor(Qt::red));
    options.placement = Desktop::Mode::Fit;
    QVERIFY(desktop.apply(options, &error));
    image = desktop.backdrop({8, 8}, 2.0);
    QCOMPARE(image.size(), QSize(16, 16));
    QCOMPARE(image.pixelColor(0, 3), QColor(Qt::blue));
    QCOMPARE(image.pixelColor(0, 4), QColor(Qt::red));
    Desktop restored(config, dir.filePath("Desktop"));
    QCOMPARE(restored.options(), options);
    QVERIFY(!restored.wallpaper().isNull());
    const auto saved = options;
    options.image = dir.filePath("missing.png");
    QVERIFY(!desktop.apply(options, &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(desktop.options(), saved);
    options = saved;
    options.color = QColor("#80336699");
    QVERIFY(!desktop.apply(options, &error));
    options = saved;
    options.image.clear();
    QVERIFY(desktop.apply(options, &error));
    QVERIFY(desktop.wallpaper().isNull());
    QCOMPARE(desktop.backdrop({8, 8}).pixelColor(4, 4), QColor(Qt::blue));
}

void DesktopTest::showDesktopAndRouting()
{
    QTemporaryDir directory;
    const auto environment = isolateDesktop(directory);
    QWaylandCompositor compositor;
    const bqs::deco::Decoration decoration(QGuiApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    manager.setOutputSize({1024, 768});
    Shell shell(&manager, QStringLiteral("desktop-test"));
    shell.setOutputSize({1024, 768});
    auto *visible = manager.addWindow(new TestSurface);
    auto *hidden = manager.addWindow(new TestSurface);
    manager.setMinimized(hidden, true);
    manager.activate(visible);
    QKeyEvent show(QEvent::KeyPress, Qt::Key_D, Qt::MetaModifier);
    QVERIFY(shell.handleKeyPress(&show));
    QVERIFY(visible->isMinimized());
    QVERIFY(hidden->isMinimized());
    QVERIFY(shell.handleKeyPress(&show));
    QVERIFY(!visible->isMinimized());
    QVERIFY(hidden->isMinimized());
    QCOMPARE(manager.activeWindow(), visible);
    // A plain colour is cleared by the renderer: no desktop image to draw.
    QVERIFY(!shell.desktopView(QRect(0, 0, 1024, 768)));
    // The backdrop must never cover a client during input hit testing.
    QVERIFY(!shell.coversPoint({100, 100}));
    QVERIFY(!shell.handlePointerPress({100, 100}, Qt::LeftButton));
    QKeyEvent letter(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier);
    QVERIFY(!shell.handleKeyPress(&letter));
    QVERIFY(shell.handleDesktopPress({200, 500}, Qt::LeftButton));
    QVERIFY(shell.handleKeyPress(&letter));
}

/*
 * Desktop and Displays are clients with windows of their own, so they get
 * a tab, a place in the stack and the Deskbar like any other window. The shell
 * starts them, or raises the window of the one that is running.
 */
void DesktopTest::preferencesAreApplications()
{
    QTemporaryDir directory;
    const auto environment = isolateDesktop(directory);
    QWaylandCompositor compositor;
    const bqs::deco::Decoration decoration(QGuiApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    manager.setOutputSize({1024, 768});
    Shell shell(&manager, QStringLiteral("preferences-test"));
    shell.setOutputSize({1024, 768});
    const qsizetype layers = shell.layers().size();
    QSignalSpy requested(&shell, &Shell::preferencesRequested);
    shell.openDesktopSettings();
    shell.openDisplaySettings();
    QCOMPARE(requested.size(), 2);
    QCOMPARE(requested[0][0].toString(), QStringLiteral("bqs-desktop-settings"));
    QCOMPARE(requested[1][0].toString(), QStringLiteral("bqs-display-settings"));
    QCOMPARE(shell.layers().size(), layers);

    auto *other = manager.addWindow(new TestSurface);
    auto *preferences = manager.addWindow(new TestSurface(QStringLiteral("bqs-desktop-settings")));
    manager.setMinimized(preferences, true);
    manager.activate(other);
    shell.openDesktopSettings();
    QVERIFY(!preferences->isMinimized());
    QCOMPARE(manager.activeWindow(), preferences);
}

//! org.bqs.Desktop, through the backend class the Desktop preferences use.
void DesktopTest::desktopServiceOverBus()
{
    QTemporaryDir dir;
    Desktop desktop(dir.filePath("config.ini"), dir.filePath("Desktop"));
    DesktopService service(&desktop);
    QVERIFY2(QDBusConnection::sessionBus().isConnected(), "run under dbus-run-session");
    QVERIFY(exportSettingsService(&service, bqs::settings::bus::desktopPath));
    const auto withdraw = qScopeGuard([] { withdrawSettingsService(bqs::settings::bus::desktopPath); });

    bqs::preferences::BusDesktopBackend backend;
    QVERIFY(backend.isConnected());
    QCOMPARE(backend.settings(), desktop.options());
    QSignalSpy changed(&backend, &bqs::preferences::DesktopBackend::changed);
    auto settings = backend.settings();
    settings.color = QColor("#234567");
    settings.placement = bqs::settings::Placement::Stretched;
    QCOMPARE(backend.apply(settings), QString());
    QCOMPARE(desktop.options().color, QColor("#234567"));
    QCOMPARE(desktop.options().placement, bqs::settings::Placement::Stretched);
    QCOMPARE(bqs::settings::DesktopSettings::load(dir.filePath("config.ini")), desktop.options());
    QTRY_VERIFY(changed.size() >= 1);
    // B.QS validates; a bad colour is refused with a reason and changes nothing.
    settings.color = QColor();
    QVERIFY(!backend.apply(settings).isEmpty());
    QCOMPARE(desktop.options().color, QColor("#234567"));
    settings.color = QColor("#234567");
    settings.image = dir.filePath("missing.png");
    QVERIFY(!backend.apply(settings).isEmpty());
    QVERIFY(desktop.options().image.isEmpty());
}

void DesktopTest::desktopWindow()
{
    QTemporaryDir directory;
    const auto environment = isolateDesktop(directory);
    FakeDesktopBackend backend;
    bqs::preferences::DesktopWindow window(&backend);
    window.show();
    QCOMPARE(window.draft(), backend.current);
    auto *apply = window.findChild<QPushButton *>(QStringLiteral("desktopApply"));
    auto *revert = window.findChild<QPushButton *>(QStringLiteral("desktopRevert"));
    auto *red = window.findChild<QSpinBox *>(QStringLiteral("desktopChannel0"));
    auto *placement = window.findChild<QComboBox *>(QStringLiteral("desktopPlacement"));
    auto *image = window.findChild<QComboBox *>(QStringLiteral("desktopImage"));
    auto *preview = window.findChild<QLabel *>(QStringLiteral("desktopPreview"));
    QVERIFY(apply && revert && red && placement && image && preview);
    // Nothing to apply or revert until something is edited.
    QVERIFY(!apply->isEnabled());
    QVERIFY(!revert->isEnabled());
    QVERIFY(!preview->pixmap().isNull());
    QCOMPARE(image->itemData(0).toString(), QString());
    QCOMPARE(image->itemText(image->count() - 1), QStringLiteral("Other…"));

    red->setValue(200);
    placement->setCurrentIndex(placement->findData(int(bqs::settings::Placement::Fit)));
    QCOMPARE(window.draft().color.red(), 200);
    QCOMPARE(window.draft().placement, bqs::settings::Placement::Fit);
    QVERIFY(apply->isEnabled());
    QTest::mouseClick(apply, Qt::LeftButton);
    QCOMPARE(backend.applied.size(), 1);
    QCOMPARE(backend.applied.first().color.red(), 200);
    QCOMPARE(backend.applied.first().placement, bqs::settings::Placement::Fit);
    QVERIFY(!apply->isEnabled());

    placement->setCurrentIndex(placement->findData(int(bqs::settings::Placement::Centered)));
    QVERIFY(revert->isEnabled());
    QTest::mouseClick(revert, Qt::LeftButton);
    QCOMPARE(window.draft().placement, bqs::settings::Placement::Fit);
    QCOMPARE(window.draft(), backend.current);

    // A change applied elsewhere shows up when there are no edits here.
    backend.current.color = QColor("#102030");
    emit backend.changed();
    QCOMPARE(window.draft().color, QColor("#102030"));
}

void DesktopTest::wallpaperPackages()
{
    QTemporaryDir data;
    const QDir root(data.path());
    QImage pixel(1, 1, QImage::Format_RGB32);
    pixel.fill(Qt::red);
    QVERIFY(root.mkpath(QStringLiteral("wallpapers/Pkg/contents/images")));
    QVERIFY(root.mkpath(QStringLiteral("backgrounds")));
    for (const char *name : {"1280x800.png", "1920x1080.png", "3840x2160.png"})
        QVERIFY(pixel.save(root.filePath(QStringLiteral("wallpapers/Pkg/contents/images/") + QLatin1String(name))));
    QVERIFY(pixel.save(root.filePath(QStringLiteral("backgrounds/Loose.png"))));
    const QByteArray old = qgetenv("XDG_DATA_DIRS");
    qputenv("XDG_DATA_DIRS", data.path().toUtf8());
    const auto restore = qScopeGuard([old] { qputenv("XDG_DATA_DIRS", old); });
    const auto path = [](const QList<QPair<QString, QString>> &list, const QString &name) {
        for (const auto &[entry, file] : list) {
            if (entry == name)
                return QFileInfo(file).fileName();
        }
        return QString();
    };
    // One entry per package, named after it: the smallest image that covers
    // the screen, or the largest when none does.
    auto found = bqs::preferences::DesktopWindow::installedWallpapers({1920, 1080});
    QCOMPARE(path(found, QStringLiteral("Pkg")), QStringLiteral("1920x1080.png"));
    QCOMPARE(path(found, QStringLiteral("Loose")), QStringLiteral("Loose.png"));
    found = bqs::preferences::DesktopWindow::installedWallpapers({1600, 1200});
    QCOMPARE(path(found, QStringLiteral("Pkg")), QStringLiteral("3840x2160.png"));
    found = bqs::preferences::DesktopWindow::installedWallpapers({5120, 2880});
    QCOMPARE(path(found, QStringLiteral("Pkg")), QStringLiteral("3840x2160.png"));
}

QTEST_MAIN(DesktopTest)
#include "tst_desktop.moc"
