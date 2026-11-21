#include "platform/DisplayManager.hpp"
#include "compositor/SurfaceView.hpp"
#include "platform/backend/DrmMode.hpp"
#include "apps/displays/DisplaysBackend.hpp"
#include "apps/displays/DisplaysWindow.hpp"
#include "decorations/BeDecoration.hpp"
#include "settings/DeskbarSettings.hpp"
#include "settings/SettingsBus.hpp"
#include "shell/SettingsService.hpp"
#include "shell/Shell.hpp"
#include "shell/ShellWidget.hpp"
#include "shell/deskbar/Deskbar.hpp"
#include "shell/deskbar/RunningAppWidget.hpp"
#include "wm/ShellSurface.hpp"
#include "wm/Window.hpp"
#include "wm/WindowManager.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDBusConnection>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTest>
#include <QWaylandCompositor>
#include <QWaylandOutput>

using namespace bqs::platform;

namespace {
QList<bqs::platform::Display> twoDisplays()
{
    const QWaylandOutputMode mode({1280, 800}, 60000);
    const QList<QWaylandOutputMode> modes = {mode, {{1280, 800}, 59940}, {{800, 600}, 75000}};
    return {{{QStringLiteral("DP-1"), mode, {}, 96, true, true}, {}, {340, 210}, modes},
            {{QStringLiteral("HDMI-1"), mode, {1280, 0}, 96, true, false}, {}, {340, 210}, modes}};
}

class TestSurface final : public bqs::wm::ShellSurface
{
public:
    QWaylandSurface *surface() const override { return nullptr; }
    QString title() const override { return QStringLiteral("Display test window"); }
    QRect windowGeometry() const override { return {0, 0, 320, 200}; }
    void configure(const QSize &, bool, bool, bool, bool) override { }
    void requestClose() override { }
    void fullscreen(bool active) { emit fullscreenRequested(active); }
    void maximize(bool active = true) { emit maximizeRequested(active); }
};
}

class DisplaysTest final : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void initTestCase()
    {
        bqs::shell::ShellWidget::disableBackingStoreBlits();
        // The user's Deskbar pins would add rows to every shell built here.
        qputenv("BQS_DESKBAR_SETTINGS_FILE", m_pins.filePath(QStringLiteral("deskbar.ini")).toUtf8());
    }
    void validation();
    void timedRevertAndPersistence();
    void backendFailureRollsBack();
    void geometryAndPointerGaps();
    void hostResizeKeepsOutputsApart();
    void placementFullscreenAndRemoval();
    void settingsControls();
    void displaysPin();
    void crtcMatchingAndRefresh();
private:
    QTemporaryDir m_pins;
};

void DisplaysTest::validation()
{
    DisplayManager manager;
    manager.setDisplays(twoDisplays());
    const auto original = manager.configurations();
    QString error;
    QVERIFY(DisplayManager::validate(manager.displays(), original, &error));
    const auto invalid = [&](const auto &edit) {
        auto candidate = original;
        edit(candidate);
        error.clear();
        const bool valid = DisplayManager::validate(manager.displays(), candidate, &error);
        return !valid && !error.isEmpty();
    };
    QVERIFY(invalid([](auto &c) { for (auto &d : c) { d.enabled = false; d.primary = false; } }));
    QVERIFY(invalid([](auto &c) { c[1].primary = true; }));
    QVERIFY(invalid([](auto &c) { c[0].primary = false; }));
    QVERIFY(invalid([](auto &c) { c[0].enabled = false; }));
    QVERIFY(invalid([](auto &c) { c[1].position = {100, 0}; }));
    QVERIFY(invalid([](auto &c) { c[1].mode = QWaylandOutputMode({1280, 800}, 60001); }));
    QVERIFY(invalid([](auto &c) { c[1].dpi = 0; }));
    QVERIFY(invalid([](auto &c) { c[1].id = c[0].id; }));
    QVERIFY(invalid([](auto &c) { c.removeLast(); }));
    QVERIFY(invalid([](auto &c) { c[1].position = {40000, 0}; }));
}

void DisplaysTest::crtcMatchingAndRefresh()
{
    QCOMPARE(bqs::assignCrtcs({{10, 20}, {10}}), QList<uint32_t>({20, 10}));
    QCOMPARE(bqs::assignCrtcs({{10}, {10}}), QList<uint32_t>({10, 0}));
    QCOMPARE(bqs::assignCrtcs({{30}, {}, {10, 20}, {10}}), QList<uint32_t>({30, 0, 20, 10}));
    drmModeModeInfo mode = {};
    mode.hdisplay = 1920;
    mode.vdisplay = 1080;
    mode.clock = 148352;
    mode.htotal = 2200;
    mode.vtotal = 1125;
    QCOMPARE(bqs::waylandMode(mode).refreshRate(), 59940);
    mode.flags = DRM_MODE_FLAG_INTERLACE;
    QCOMPARE(bqs::waylandMode(mode).refreshRate(), 119880);
}

void DisplaysTest::timedRevertAndPersistence()
{
    QTemporaryDir temporary;
    const QString path = temporary.filePath(QStringLiteral("displays.ini"));
    DisplayManager manager(nullptr, path);
    manager.setDisplays(twoDisplays());
    auto hardware = manager.configurations();
    const auto original = hardware;
    manager.setApplyHandler([&](const auto &c, QString *) { hardware = c; return true; });
    auto candidate = original;
    candidate[1].dpi = 144;
    candidate[1].position = {-853, -200};
    QString error;
    QVERIFY2(manager.preview(candidate, &error, 40), qPrintable(error));
    QCOMPARE(hardware, candidate);
    QVERIFY(manager.previewPending());
    QTRY_VERIFY_WITH_TIMEOUT(!manager.previewPending(), 1000);
    QCOMPARE(manager.configurations(), original);
    QCOMPARE(hardware, original);
    QVERIFY2(manager.preview(candidate, &error), qPrintable(error));
    QVERIFY(manager.confirm(&error));
    QVERIFY(!manager.previewPending());
    DisplayManager restored(nullptr, path);
    restored.setDisplays(twoDisplays());
    restored.setApplyHandler([&](const auto &c, QString *) { hardware = c; return true; });
    QVERIFY2(restored.restoreSaved(&error), qPrintable(error));
    QCOMPARE(restored.configurations(), candidate);
    auto disconnected = twoDisplays();
    disconnected.removeLast();
    restored.setDisplays(disconnected);
    QVERIFY(!restored.restoreSaved(&error));
    QCOMPARE(restored.configurations(), DisplayManager::Configurations({disconnected.first().configuration}));
}

void DisplaysTest::backendFailureRollsBack()
{
    DisplayManager manager;
    manager.setDisplays(twoDisplays());
    const auto original = manager.configurations();
    auto hardware = original;
    int calls = 0;
    manager.setApplyHandler([&](const auto &c, QString *error) {
        ++calls;
        hardware = c;
        if (c[1].dpi == 192) {
            if (error)
                *error = QStringLiteral("Simulated modeset rejection");
            return false;
        }
        return true;
    });
    auto candidate = original;
    candidate[1].dpi = 192;
    QString error;
    QSignalSpy repaint(&manager, &DisplayManager::changed);
    QVERIFY(!manager.preview(candidate, &error));
    QCOMPARE(repaint.size(), 1);
    QCOMPARE(calls, 2);
    QCOMPARE(hardware, original);
    QCOMPARE(manager.configurations(), original);
    QVERIFY(!manager.previewPending());
    QCOMPARE(error, QStringLiteral("Simulated modeset rejection"));
}

void DisplaysTest::geometryAndPointerGaps()
{
    auto displays = twoDisplays();
    displays[0].configuration.position = {-1280, -800};
    displays[1].configuration.position = {0, 100};
    displays[1].configuration.dpi = 192;
    DisplayManager manager;
    manager.setDisplays(displays);
    QCOMPARE(manager.primaryGeometry(), QRect(-1280, -800, 1280, 800));
    QCOMPARE(manager.desktopGeometry(), QRect(-1280, -800, 1920, 1300));
    QCOMPARE(manager.constrainPointer({200, 200}), QPoint(200, 200));
    QCOMPARE(manager.constrainPointer({800, 200}), QPoint(639, 200));
    QCOMPARE(manager.constrainPointer({0, 50}), QPoint(0, 100));
    QCOMPARE(manager.geometryAt({0, 50}), QRect(0, 100, 640, 400));
}

void DisplaysTest::hostResizeKeepsOutputsApart()
{
    auto displays = twoDisplays();
    displays[0].resizable = true;
    DisplayManager manager;
    manager.setDisplays(displays);
    manager.updateMode(QStringLiteral("DP-1"), QWaylandOutputMode({1600, 900}, 60000));
    QCOMPARE(manager.configurations()[1].position, QPoint(1600, 0));
    QString error;
    QVERIFY2(DisplayManager::validate(manager.displays(), manager.configurations(), &error), qPrintable(error));
}

void DisplaysTest::placementFullscreenAndRemoval()
{
    QWaylandCompositor compositor;
    QWaylandOutput first(&compositor, nullptr);
    QWaylandOutput second(&compositor, nullptr);
    const bqs::deco::Decoration decoration(QGuiApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    manager.setOutputs({{&first, {-800, 0, 800, 600}, {-800, 0, 700, 600}},
                        {&second, {0, 0, 1024, 768}, {0, 0, 1024, 768}}}, &first);
    manager.setAvailableFrameRect({-800, 0, 700, 600});
    manager.pointerMove({400, 200});
    auto *surface = new TestSurface;
    auto *window = manager.addWindow(surface);
    manager.updateForFrame();
    manager.updateViewOutputs();
    QVERIFY(window->position().x() >= 0);
    QCOMPARE(window->view()->output(), &second);
    surface->fullscreen(true);
    QCOMPARE(window->clientRect(), QRect(0, 0, 1024, 768));
    manager.setOutputs({{&first, {-800, 0, 800, 600}, {-800, 0, 700, 600}},
                        {&second, {100, -500, 640, 480}, {100, -500, 640, 480}}}, &first);
    QCOMPARE(window->clientRect(), QRect(100, -500, 640, 480));
    surface->fullscreen(false);
    surface->maximize();
    QCOMPARE(window->frameRect(), QRect(100, -500, 640, 480));
    manager.setOutputs({{&first, {-800, 0, 800, 600}, {-800, 0, 700, 600}}}, &first);
    QCOMPARE(window->view()->output(), &first);
    QCOMPARE(window->frameRect(), QRect(-800, 0, 700, 600));
    manager.setAvailableFrameRect({-800, 0, 650, 600});
    QCOMPARE(window->frameRect(), QRect(-800, 0, 650, 600));
    surface->maximize(false);
    manager.updateForFrame();
    QVERIFY(window->tabRect().intersects(QRect(-800, 0, 800, 600)));
    surface->fullscreen(true);
    manager.setOutputs({{&first, {100, 200, 640, 480}, {100, 200, 640, 480}}}, &first);
    surface->fullscreen(false);
    manager.updateForFrame();
    QVERIFY(window->tabRect().intersects(QRect(100, 200, 640, 480)));
}

/*
 * A Displays pin needs B.QS's displays to start anything, and they arrive
 * after the shell is built: the pin appears then, not at the next window.
 */
void DisplaysTest::displaysPin()
{
    QTemporaryDir temporary;
    const QByteArray previous = qgetenv("BQS_DESKBAR_SETTINGS_FILE");
    const auto restore = qScopeGuard([previous] { qputenv("BQS_DESKBAR_SETTINGS_FILE", previous); });
    qputenv("BQS_DESKBAR_SETTINGS_FILE", temporary.filePath(QStringLiteral("deskbar.ini")).toUtf8());
    bqs::settings::DeskbarSettings pins;
    pins.pinned = {QStringLiteral("bqs-display-settings")};
    QVERIFY(pins.save());

    DisplayManager displays(nullptr, temporary.filePath(QStringLiteral("settings.ini")));
    displays.setDisplays(twoDisplays());
    const bqs::deco::Decoration decoration(QGuiApplication::font());
    bqs::wm::WindowManager windows(&decoration);
    windows.setOutputSize({1024, 768});
    bqs::shell::Shell shell(&windows, QStringLiteral("displays-pin-test"));
    shell.setOutputSize({1024, 768});
    const auto rows = [&shell] {
        QStringList ids;
        for (auto *row : shell.deskbar()->findChildren<bqs::shell::RunningAppWidget *>())
            ids.append(row->applicationId());
        return ids;
    };
    QVERIFY(rows().isEmpty());
    shell.setDisplayManager(&displays);
    QCOMPARE(rows(), QStringList{QStringLiteral("bqs-display-settings")});
}

/*
 * The Displays preferences, end to end: its window and session-bus backend in
 * this process, B.QS's DisplayService exported on a private bus.
 */
void DisplaysTest::settingsControls()
{
    QTemporaryDir temporary;
    DisplayManager manager(nullptr, temporary.filePath(QStringLiteral("settings.ini")));
    manager.setDisplays(twoDisplays());
    manager.setApplyHandler([](const auto &, QString *) { return true; });
    bqs::shell::DisplayService service(&manager);
    QVERIFY2(QDBusConnection::sessionBus().isConnected(), "run under dbus-run-session");
    QVERIFY(bqs::shell::exportSettingsService(&service, bqs::settings::bus::displaysPath));
    const auto withdraw = qScopeGuard([] { bqs::shell::withdrawSettingsService(bqs::settings::bus::displaysPath); });

    bqs::preferences::BusDisplaysBackend backend;
    QVERIFY(backend.isConnected());
    const auto screens = backend.screens();
    QCOMPARE(screens.size(), 2);
    QCOMPARE(screens[1].configuration.id, QStringLiteral("HDMI-1"));
    QCOMPARE(screens[1].modes.size(), 3);
    QCOMPARE(screens[1].physicalSize, QSize(340, 210));

    bqs::preferences::DisplaysWindow view(&backend);
    view.show();
    auto *display = view.findChild<QComboBox *>(QStringLiteral("displaysDisplay"));
    auto *dpi = view.findChild<QSpinBox *>(QStringLiteral("displaysDpi"));
    auto *primary = view.findChild<QCheckBox *>(QStringLiteral("displaysPrimary"));
    auto *resolution = view.findChild<QComboBox *>(QStringLiteral("displaysResolution"));
    auto *apply = view.findChild<QPushButton *>(QStringLiteral("displaysApply"));
    auto *revert = view.findChild<QPushButton *>(QStringLiteral("displaysRevert"));
    auto *keep = view.findChild<QPushButton *>(QStringLiteral("displaysKeep"));
    QVERIFY(display && dpi && primary && resolution && apply && revert && keep);
    QVERIFY(!apply->isEnabled());
    QCOMPARE(resolution->count(), 2);
    display->setCurrentIndex(1);
    dpi->setValue(144);
    QTest::mouseClick(primary, Qt::LeftButton, Qt::NoModifier, QPoint(8, primary->height() / 2));
    QVERIFY(apply->isEnabled());
    QTest::mouseClick(apply, Qt::LeftButton);
    QVERIFY(manager.previewPending());
    QCOMPARE(manager.configurations()[1].dpi, 144);
    QVERIFY(manager.configurations()[1].primary);
    QVERIFY(!manager.configurations()[0].primary);
    QVERIFY(keep->isVisible());
    QVERIFY(!apply->isVisible());
    QTest::mouseClick(revert, Qt::LeftButton);
    QVERIFY(!manager.previewPending());
    QCOMPARE(manager.configurations()[1].dpi, 96);

    // Keep confirms; closing the window with a preview pending reverts it.
    dpi->setValue(120);
    QTest::mouseClick(apply, Qt::LeftButton);
    QVERIFY(manager.previewPending());
    QTest::mouseClick(keep, Qt::LeftButton);
    QVERIFY(!manager.previewPending());
    QCOMPARE(manager.configurations()[1].dpi, 120);
    resolution->setCurrentIndex(1);
    QTest::mouseClick(apply, Qt::LeftButton);
    QVERIFY(manager.previewPending());
    QCOMPARE(manager.configurations()[1].mode.size(), QSize(800, 600));
    view.close();
    QVERIFY(!manager.previewPending());
    QCOMPARE(manager.configurations()[1].mode.size(), QSize(1280, 800));

    // An impossible layout is refused by B.QS, and the window says why.
    bqs::preferences::DisplaysWindow again(&backend);
    auto *x = again.findChild<QSpinBox *>(QStringLiteral("displaysX"));
    again.findChild<QComboBox *>(QStringLiteral("displaysDisplay"))->setCurrentIndex(1);
    x->setValue(0);
    QTest::mouseClick(again.findChild<QPushButton *>(QStringLiteral("displaysApply")), Qt::LeftButton);
    QVERIFY(!manager.previewPending());
    QVERIFY(again.findChild<QLabel *>(QStringLiteral("displaysStatus"))->text().contains(QStringLiteral("overlap")));
}

QTEST_MAIN(DisplaysTest)
#include "tst_displays.moc"
