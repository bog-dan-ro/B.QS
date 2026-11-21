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
    void iconWatchAndCache();
    void labelsOnBackdrop();
    void showDesktopAndRouting();
    void preferencesAreApplications();
    void desktopServiceOverBus();
    void desktopWindow();
    void wallpaperPackages();
    void iconsWithoutTheme();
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
    Desktop desktop(config, dir.filePath("Desktop"));
    auto options = desktop.options();
    options.color = Qt::blue;
    options.image = dir.filePath("image.png");
    options.icons = false;
    QString error;
    QVERIFY2(desktop.apply(options, &error), qPrintable(error));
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

void DesktopTest::labelsOnBackdrop()
{
    // Tracker draws an icon's name straight onto the desktop; only a selected
    // name gets a box, in the text colour, with the text inverted.
    QTemporaryDir dir;
    QVERIFY(QDir().mkpath(dir.filePath("Desktop")));
    QFile file(dir.filePath("Desktop/a-rather-long-file-name.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    Desktop desktop(dir.filePath("config.ini"), dir.filePath("Desktop"));
    DesktopView view(&desktop, true);
    view.resize(800, 600);
    view.show();
    QCOMPARE(desktop.icons().size(), 2);
    const QRect cell = view.iconRect(1);
    // The name is wider than the icon, so this corner is label padding.
    QVERIFY(cell.width() > 32);
    const QPoint padding(cell.left(), cell.bottom());
    QCOMPARE(view.backingImage(1.0).pixelColor(padding), desktop.options().color);
    QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    QVERIFY(view.handleKey(&down));
    QVERIFY(view.handleKey(&down));
    QCoreApplication::processEvents();
    // White, not black: the default desktop blue is dark.
    QCOMPARE(view.backingImage(1.0).pixelColor(padding), QColor(Qt::white));

    // "Icon label outline" rings white text in black; without it there is no
    // black in the label at all, antialiasing included.
    const auto blackPixels = [&view](const QRect &area) {
        const QImage image = view.backingImage(1.0);
        int count = 0;
        for (int y = area.top(); y <= area.bottom(); ++y) {
            for (int x = area.left(); x <= area.right(); ++x)
                count += image.pixelColor(x, y) == QColor(Qt::black);
        }
        return count;
    };
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QVERIFY(view.handleKey(&escape));
    QCoreApplication::processEvents();
    const QRect label = view.iconRect(1).adjusted(0, 36, 0, 0);
    QCOMPARE(blackPixels(label), 0);
    auto options = desktop.options();
    options.iconLabelOutline = true;
    QString error;
    QVERIFY2(desktop.apply(options, &error), qPrintable(error));
    QCoreApplication::processEvents();
    QVERIFY(blackPixels(view.iconRect(1).adjusted(0, 36, 0, 0)) > 10);
}

void DesktopTest::iconWatchAndCache()
{
    QTemporaryDir dir;
    Desktop desktop(dir.filePath("config.ini"), dir.filePath("Desktop"));
    DesktopView view(&desktop, true);
    view.resize(800, 600);
    view.show();
    QCoreApplication::processEvents();
    const QImage original = view.backingImage(1.0);
    const auto revision = view.revision();
    QSignalSpy damage(&view, &ShellWidget::damaged);
    QTest::qWait(80);
    view.backingImage(1.0);
    QCOMPARE(view.revision(), revision);
    QCOMPARE(damage.size(), 0);
    QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    QVERIFY(view.handleKey(&down));
    QCoreApplication::processEvents();
    const QImage selected = view.backingImage(1.0);
    QVERIFY(selected != original);
    QVERIFY(view.revisionDamage().boundingRect().width() < view.width());
    QVERIFY(view.revisionDamage().boundingRect().height() < view.height());
    QSignalSpy activated(&view, &DesktopView::activated);
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QVERIFY(view.handleKey(&enter));
    QCOMPARE(activated.size(), 1);
    // A folder created after startup is discovered without a polling timer.
    QVERIFY(QDir().mkpath(desktop.directory()));
    QFile file(QDir(desktop.directory()).filePath("hello.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("hello\n");
    file.close();
    QTRY_COMPARE(desktop.icons().size(), 2);
    QCOMPARE(desktop.icons()[1].name, QStringLiteral("hello.txt"));
    const QString launcherFile = dir.filePath("demo.desktop");
    QFile launcher(launcherFile);
    QVERIFY(launcher.open(QIODevice::WriteOnly));
    launcher.write("[Desktop Entry]\nType=Application\nName=Demo\nExec=/bin/true\n");
    launcher.close();
    ApplicationEntry application;
    application.desktopFile = launcherFile;
    QString error;
    QVERIFY(desktop.addShortcut(application, &error));
    QCOMPARE(desktop.icons().size(), 3);
    QVERIFY(!desktop.addShortcut(application, &error));
    QVERIFY(QFile::remove(file.fileName()));
    QTRY_COMPARE(desktop.icons().size(), 2);
    DesktopView secondary(&desktop, false);
    secondary.resize(800, 600);
    secondary.show();
    QCoreApplication::processEvents();
    const auto secondaryImage = secondary.backingImage(1.0);
    QCOMPARE(secondaryImage.pixelColor(20, 20), desktop.options().color);
}

void DesktopTest::showDesktopAndRouting()
{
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
    settings.icons = false;
    settings.iconLabelOutline = true;
    QCOMPARE(backend.apply(settings), QString());
    QCOMPARE(desktop.options().color, QColor("#234567"));
    QVERIFY(!desktop.options().icons);
    QVERIFY(desktop.options().iconLabelOutline);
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
    auto *outline = window.findChild<QCheckBox *>(QStringLiteral("desktopOutline"));
    auto *image = window.findChild<QComboBox *>(QStringLiteral("desktopImage"));
    auto *preview = window.findChild<QLabel *>(QStringLiteral("desktopPreview"));
    QVERIFY(apply && revert && red && outline && image && preview);
    // Nothing to apply or revert until something is edited.
    QVERIFY(!apply->isEnabled());
    QVERIFY(!revert->isEnabled());
    QVERIFY(!preview->pixmap().isNull());
    QCOMPARE(image->itemData(0).toString(), QString());
    QCOMPARE(image->itemText(image->count() - 1), QStringLiteral("Other…"));

    red->setValue(200);
    outline->setChecked(true);
    QCOMPARE(window.draft().color.red(), 200);
    QVERIFY(window.draft().iconLabelOutline);
    QVERIFY(apply->isEnabled());
    QTest::mouseClick(apply, Qt::LeftButton);
    QCOMPARE(backend.applied.size(), 1);
    QCOMPARE(backend.applied.first().color.red(), 200);
    QVERIFY(backend.applied.first().iconLabelOutline);
    QVERIFY(!apply->isEnabled());

    outline->setChecked(false);
    QVERIFY(revert->isEnabled());
    QTest::mouseClick(revert, Qt::LeftButton);
    QVERIFY(outline->isChecked());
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

void DesktopTest::iconsWithoutTheme()
{
    QTemporaryDir directory;
    const auto paths = QIcon::themeSearchPaths();
    const auto fallbacks = QIcon::fallbackSearchPaths();
    const auto theme = QIcon::themeName();
    const auto fallbackTheme = QIcon::fallbackThemeName();
    const auto restore = qScopeGuard([=] {
        QIcon::setThemeSearchPaths(paths);
        QIcon::setFallbackSearchPaths(fallbacks);
        QIcon::setThemeName(theme);
        QIcon::setFallbackThemeName(fallbackTheme);
    });
    QIcon::setThemeSearchPaths({directory.path()});
    QIcon::setFallbackSearchPaths({});
    QIcon::setThemeName(QStringLiteral("bqs-missing-theme"));
    QIcon::setFallbackThemeName({});
    const auto desktopDirectory = directory.filePath("Desktop");
    QVERIFY(QDir().mkpath(QDir(desktopDirectory).filePath("Folder")));
    QFile file(QDir(desktopDirectory).filePath("document.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("text\n");
    file.close();
    Desktop desktop(directory.filePath("config.ini"), desktopDirectory);
    QCOMPARE(desktop.icons().size(), 3);
    const auto home = desktop.icons()[0].icon.pixmap(32, 32).toImage();
    const auto folder = desktop.icons()[1].icon.pixmap(32, 32).toImage();
    const auto document = desktop.icons()[2].icon.pixmap(32, 32).toImage();
    QVERIFY(!home.isNull());
    QVERIFY(!folder.isNull());
    QVERIFY(!document.isNull());
    QVERIFY(folder != document);
}

QTEST_MAIN(DesktopTest)
#include "tst_desktop.moc"
