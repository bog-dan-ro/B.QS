#include "shell/Desktop.hpp"
#include "shell/DesktopSettingsView.hpp"
#include "shell/Session.hpp"
#include "shell/Shell.hpp"
#include "shell/MenuView.hpp"
#include "decorations/BeDecoration.hpp"
#include "wm/ShellSurface.hpp"
#include "wm/Window.hpp"
#include "wm/WindowManager.hpp"

#include <QCheckBox>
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

QPoint outputPosition(const Shell &shell, QWidget *widget, const QPoint &local)
{
    for (const auto &layer : shell.layers()) {
        if (layer.widget == widget->window())
            return layer.geometry.topLeft() + widget->mapTo(layer.widget, local);
    }
    return {-10000, -10000};
}

bool click(Shell &shell, QWidget *widget, const QPoint &local)
{
    const auto position = outputPosition(shell, widget, local);
    return shell.handlePointerPress(position, Qt::LeftButton)
        && shell.handlePointerRelease(position, Qt::LeftButton);
}

DesktopSettingsView *settingsView(const Shell &shell)
{
    for (const auto &layer : shell.layers()) {
        if (auto *view = qobject_cast<DesktopSettingsView *>(layer.widget))
            return view;
    }
    return nullptr;
}
}

class TestSurface final : public bqs::wm::ShellSurface
{
public:
    QWaylandSurface *surface() const override { return nullptr; }
    QString title() const override { return QStringLiteral("Desktop test window"); }
    QRect windowGeometry() const override { return {0, 0, 320, 200}; }
    void configure(const QSize &, bool, bool, bool, bool) override { }
    void requestClose() override { }
};

class DesktopTest final : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        ShellWidget::disableBackingStoreBlits();
    }
    void placementPersistenceAndFailure();
    void iconWatchAndCache();
    void labelsOnBackdrop();
    void settingsAndChooser();
    void showDesktopAndRouting();
    void chooserThroughShell();
    void iconsWithoutTheme();
    void settingsTitleBar();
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
    options.mode = Desktop::Mode::Stretched;
    QVERIFY(desktop.apply(options, &error));
    image = desktop.backdrop({8, 8});
    QCOMPARE(image.pixelColor(0, 0), QColor(Qt::red));
    QCOMPARE(image.pixelColor(7, 7), QColor(Qt::red));
    options.mode = Desktop::Mode::Fit;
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

void DesktopTest::settingsAndChooser()
{
    QTemporaryDir dir;
    Desktop desktop(dir.filePath("config.ini"), dir.filePath("Desktop"));
    Session session(QStringLiteral("desktop-test"));
    DesktopSettingsView settings(&desktop, &session);
    settings.resize(settings.sizeHint());
    settings.show();
    auto *color = settings.findChild<QLineEdit *>(QStringLiteral("desktopColor"));
    auto *apply = settings.findChild<QPushButton *>(QStringLiteral("applyDesktop"));
    auto *icons = settings.findChild<QCheckBox *>(QStringLiteral("desktopIcons"));
    QVERIFY(color && apply && icons);
    color->setText(QStringLiteral("#234567"));
    icons->setChecked(false);
    apply->click();
    QCOMPARE(desktop.options().color, QColor("#234567"));
    QVERIFY(!desktop.options().icons);
    color->setText(QStringLiteral("invalid"));
    apply->click();
    QCOMPARE(desktop.options().color, QColor("#234567"));
    QVERIFY(!settings.findChild<QLabel *>(QStringLiteral("desktopStatus"))->text().isEmpty());
    QSignalSpy close(&settings, &DesktopSettingsView::closeRequested);
    for (auto *button : settings.findChildren<QPushButton *>()) {
        if (button->text().contains(QStringLiteral("Browse"))) {
            button->click();
            break;
        }
    }
    auto *chooser = settings.findChild<QWidget *>(QStringLiteral("wallpaperChooser"));
    QVERIFY(chooser);
    QVERIFY(!chooser->isWindow());
    settings.escape();
    QCOMPARE(close.size(), 0);
    settings.escape();
    QCOMPARE(close.size(), 1);
    settings.refresh();
    settings.backingImage(1.0).save(qEnvironmentVariable("BQS_DESKTOP_PREVIEW", dir.filePath("settings.png")));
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
    shell.openDesktopSettings();
    QVERIFY(shell.layers().last().widget->objectName() == QStringLiteral("desktopSettings"));
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QVERIFY(shell.handleKeyPress(&escape));
    QVERIFY(!shell.layers().last().widget->objectName().contains(QStringLiteral("Settings")));
}

void DesktopTest::chooserThroughShell()
{
    QTemporaryDir directory;
    const auto environment = isolateDesktop(directory);
    const auto folder = directory.filePath(QString::fromUtf8("Poze și imagini"));
    QVERIFY(QDir().mkpath(folder));
    QImage image(8, 8, QImage::Format_RGBA8888);
    image.fill(Qt::red);
    const auto imagePath = QDir(folder).filePath("wallpaper.png");
    QVERIFY(image.save(imagePath));
    QWaylandCompositor compositor;
    bqs::deco::Decoration decoration(QGuiApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    manager.setOutputSize({1024, 768});
    Shell shell(&manager, QStringLiteral("chooser-input-test"));
    shell.setOutputSize({1024, 768});
    shell.openDesktopSettings();
    auto *view = settingsView(shell);
    QVERIFY(view);
    auto *imageEdit = view->findChild<QLineEdit *>(QStringLiteral("desktopImage"));
    imageEdit->setText(directory.filePath("seed.png"));
    QCoreApplication::processEvents();
    QPushButton *browse = nullptr;
    for (auto *button : view->findChildren<QPushButton *>()) {
        if (button->text().contains(QStringLiteral("Browse"))) browse = button;
    }
    QVERIFY(browse);
    QVERIFY(click(shell, browse, browse->rect().center()));
    QCoreApplication::processEvents();
    auto *picker = view->findChild<QWidget *>(QStringLiteral("wallpaperChooser"));
    QVERIFY(picker);
    auto *files = picker->findChild<QListWidget *>();
    auto *path = picker->findChild<QLineEdit *>();
    QVERIFY(files && path);
    const auto row = [files](const QString &name) {
        const auto matches = files->findItems(name, Qt::MatchExactly);
        return matches.isEmpty() ? nullptr : matches.first();
    };
    const auto clickRow = [&](const QString &name) {
        auto *item = row(name);
        if (!item) return false;
        files->scrollToItem(item);
        return click(shell, files->viewport(), files->visualItemRect(item).center());
    };
    const auto folderLabel = QFileInfo(folder).fileName() + QLatin1Char('/');
    // Two presses/releases through Shell, as real compositor input arrives.
    QVERIFY(clickRow(folderLabel));
    QVERIFY(clickRow(folderLabel));
    QCOMPARE(path->text(), folder);
    QPushButton *open = nullptr;
    for (auto *button : picker->findChildren<QPushButton *>()) {
        if (button->text() == QStringLiteral("Open")) open = button;
    }
    QVERIFY(open);
    QVERIFY(clickRow(QStringLiteral("../")));
    QVERIFY(click(shell, open, open->rect().center()));
    QCOMPARE(path->text(), directory.path());
    QVERIFY(clickRow(folderLabel));
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QVERIFY(shell.handleKeyPress(&enter));
    QCOMPARE(path->text(), folder);
    QVERIFY(clickRow(QStringLiteral("wallpaper.png")));
    QVERIFY(click(shell, open, open->rect().center()));
    QCOMPARE(imageEdit->text(), imagePath);
    QVERIFY(click(shell, view->findChild<QPushButton *>(QStringLiteral("applyDesktop")),
                  view->findChild<QPushButton *>(QStringLiteral("applyDesktop"))->rect().center()));
    QCOMPARE(shell.findChild<Desktop *>()->options().image, imagePath);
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

void DesktopTest::settingsTitleBar()
{
    QTemporaryDir directory;
    const auto environment = isolateDesktop(directory);
    QWaylandCompositor compositor;
    bqs::deco::Decoration decoration(QGuiApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    manager.setOutputSize({1024, 768});
    Shell shell(&manager, QStringLiteral("titlebar-input-test"));
    shell.setOutputSize({1024, 768});
    shell.openDesktopSettings();
    QCoreApplication::processEvents();
    auto *view = settingsView(shell);
    QVERIFY(view);
    auto *title = view->findChild<QWidget *>(QStringLiteral("desktopTitleBar"));
    auto *close = view->findChild<QPushButton *>(QStringLiteral("closeDesktopTitleBar"));
    QVERIFY(title && close);
    auto before = shell.layers().last().geometry;
    const auto start = outputPosition(shell, title, title->rect().center());
    const QPoint delta(60, 40);
    QVERIFY(shell.handlePointerPress(start, Qt::LeftButton));
    QVERIFY(shell.handlePointerMove(start + delta));
    QVERIFY(shell.handlePointerRelease(start + delta, Qt::LeftButton));
    QCOMPARE(shell.layers().last().geometry.topLeft(), before.topLeft() + delta);
    QVERIFY(!shell.isPointerGrabbed());
    // App/Deskbar layout changes must not recenter a dialog the user moved.
    manager.addWindow(new TestSurface);
    QCoreApplication::processEvents();
    QCOMPARE(shell.layers().last().geometry.topLeft(), before.topLeft() + delta);
    manager.setOutputSize({800, 700});
    shell.setOutputSize({800, 700});
    QVERIFY(QRect(0, 0, 800, 700).contains(shell.layers().last().geometry));
    QVERIFY(click(shell, close, close->rect().center()));
    QVERIFY(!shell.desktopSettingsVisible());
}

QTEST_MAIN(DesktopTest)
#include "tst_desktop.moc"
