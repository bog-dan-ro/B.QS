#include "compositor/Compositor.hpp"
#include "compositor/SurfaceView.hpp"
#include "platform/backend/NestedWindow.hpp"
#include "shell/Shell.hpp"
#include "shell/MenuView.hpp"
#include "shell/ShellWidget.hpp"
#include "wm/Window.hpp"
#include "wm/WindowManager.hpp"
#ifdef BQS_HAVE_STYLE
#include <bqs/style/BQSStyle.hpp>
#endif

#include <QApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListView>
#include <QProcess>
#include <QScreen>
#include <QScopeGuard>
#include <QSocketNotifier>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QtPlugin>
#include <QWaylandOutput>
#include <QWaylandSurface>
#include <unistd.h>

Q_IMPORT_PLUGIN(BqsDmabufIntegrationPlugin)

namespace {

QImage readCurrentFrame()
{
    GLint viewport[4];
    glGetIntegerv(GL_VIEWPORT, viewport);
    QImage image(viewport[2], viewport[3], QImage::Format_RGBA8888);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_PACK_SKIP_ROWS, 0);
    glReadPixels(0, 0, image.width(), image.height(), GL_RGBA, GL_UNSIGNED_BYTE, image.bits());
    return image.flipped(Qt::Vertical);
}

//! A real Wayland client in a separate process, controlled through stdin.
class Probe final : public QWidget
{
public:
    QColor color = QColor(QStringLiteral("#22bb44"));
    int clicks = 0;
    void setColor(const QColor &value)
    {
        color = value;
        auto colors = palette();
        colors.setColor(QPalette::Window, color);
        setPalette(colors);
        setAutoFillBackground(true);
    }
    void report()
    {
        QJsonArray screens;
        for (QScreen *screen : QGuiApplication::screens()) {
            const QRect geometry = screen->geometry();
            screens.append(QJsonObject{{QStringLiteral("name"), screen->name()},
                                       {QStringLiteral("x"), geometry.x()}, {QStringLiteral("y"), geometry.y()},
                                       {QStringLiteral("width"), geometry.width()}, {QStringLiteral("height"), geometry.height()},
                                       {QStringLiteral("ratio"), screen->devicePixelRatio()},
                                       {QStringLiteral("refresh"), screen->refreshRate()}});
        }
        const QJsonObject report{{QStringLiteral("screens"), screens}, {QStringLiteral("clicks"), clicks},
                                  {QStringLiteral("width"), width()}, {QStringLiteral("height"), height()},
                                  {QStringLiteral("windowRatio"), devicePixelRatioF()},
                                  {QStringLiteral("screen"), windowHandle() && windowHandle()->screen()
                                          ? windowHandle()->screen()->name() : QString()}};
        const QByteArray line = QJsonDocument(report).toJson(QJsonDocument::Compact) + '\n';
        ::write(STDOUT_FILENO, line.constData(), line.size());
    }
protected:
    void mousePressEvent(QMouseEvent *) override { ++clicks; report(); }
};

int runProbe(QApplication &app)
{
    Probe probe;
    probe.setColor(probe.color);
    probe.setWindowTitle(QStringLiteral("BQS multi-display probe"));
    probe.resize(320, 220);
    probe.show();
    QTimer reporting;
    QObject::connect(&reporting, &QTimer::timeout, &probe, [&] { probe.report(); });
    reporting.start(50);
    QByteArray input;
    QSocketNotifier notifier(STDIN_FILENO, QSocketNotifier::Read);
    QObject::connect(&notifier, &QSocketNotifier::activated, &probe, [&] {
        char bytes[1024];
        const auto count = ::read(STDIN_FILENO, bytes, sizeof(bytes));
        if (count <= 0) {
            app.quit();
            return;
        }
        input.append(bytes, count);
        while (input.contains('\n')) {
            const int end = input.indexOf('\n');
            const QByteArray command = input.left(end);
            input.remove(0, end + 1);
            if (command.startsWith("color ")) {
                probe.setColor(QColor(QString::fromUtf8(command.mid(6))));
                probe.update();
            } else if (command.startsWith("fullscreen ")) {
                for (QScreen *screen : QGuiApplication::screens()) {
                    if (screen->name() == QString::fromUtf8(command.mid(11))) {
                        probe.windowHandle()->setScreen(screen);
                        probe.showFullScreen();
                    }
                }
            } else if (command == "normal") {
                probe.showNormal();
            }
            probe.report();
        }
    });
    probe.report();
    return app.exec();
}

}

class MultiDisplayTest final : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void extendedDesktop();
};

void MultiDisplayTest::extendedDesktop()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString artifactDirectory = qEnvironmentVariable("BQS_TEST_ARTIFACTS");
    if (!artifactDirectory.isEmpty())
        QDir().mkpath(artifactDirectory);
    qputenv("BQS_SETTINGS_FILE", temporary.filePath(QStringLiteral("settings.ini")).toUtf8());
    bqs::Compositor compositor;
    compositor.setSocketName(QStringLiteral("bqs-displays-test-%1").arg(QCoreApplication::applicationPid()).toUtf8());
    bqs::NestedWindow left(&compositor, QStringLiteral("Nested-1"));
    bqs::NestedWindow right(&compositor, QStringLiteral("Nested-2"));
    const QWaylandOutputMode mode({640, 480}, 60000);
    for (int index = 0; index < 2; ++index) {
        auto *window = index == 0 ? &left : &right;
        window->resize(mode.size());
        window->setTitle(QStringLiteral("BQS display integration test %1").arg(index + 1));
        compositor.addOutput({{QStringLiteral("Nested-%1").arg(index + 1), mode, {index * 640, 0}, 96, true, index == 0},
                              QStringLiteral("Integration test display"), {}, {mode, {{800, 600}, 60000}}, true}, window);
    }
    auto *manager = compositor.displayManager();
    manager->setApplyHandler([&](const auto &configurations, QString *) {
        for (const auto &c : configurations)
            (c.id == QStringLiteral("Nested-1") ? left : right).applyConfiguration(c);
        return true;
    });
    // Capture the current draw buffer before swap makes its contents undefined.
    // QOpenGLWindow::grabFramebuffer() can bind a different read framebuffer.
    QImage leftFrame, rightFrame;
    quint64 leftFrames = 0;
    connect(&left, &bqs::NestedWindow::frameRendered, this, [&] { leftFrame = readCurrentFrame(); ++leftFrames; });
    connect(&right, &bqs::NestedWindow::frameRendered, this, [&] { rightFrame = readCurrentFrame(); });
    left.show();
    right.show();
    QVERIFY(QTest::qWaitForWindowExposed(&left));
    QVERIFY(QTest::qWaitForWindowExposed(&right));
    auto *wm = compositor.findChild<bqs::wm::WindowManager *>();
    auto *shell = compositor.findChild<bqs::shell::Shell *>();
    QVERIFY(wm && shell);
    QProcess client;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("wayland"));
    environment.insert(QStringLiteral("WAYLAND_DISPLAY"), QString::fromUtf8(compositor.socketName()));
    environment.insert(QStringLiteral("QT_WAYLAND_CLIENT_BUFFER_INTEGRATION"), QStringLiteral("shm"));
    environment.insert(QStringLiteral("QT_WAYLAND_DISABLE_WINDOWDECORATION"), QStringLiteral("1"));
    environment.remove(QStringLiteral("QT_SCALE_FACTOR"));
    environment.insert(QStringLiteral("QT_ENABLE_HIGHDPI_SCALING"), QStringLiteral("1"));
    bqs::shell::ShellWidget::restoreClientEnvironment(environment);
    client.setProcessEnvironment(environment);
    QByteArray output;
    QJsonObject report;
    const auto stopClient = qScopeGuard([&] {
        if (client.state() != QProcess::NotRunning) {
            client.kill();
            client.waitForFinished();
        }
        client.disconnect(this);
    });
    connect(&client, &QProcess::readyReadStandardOutput, this, [&] {
        output += client.readAllStandardOutput();
        while (output.contains('\n')) {
            const int end = output.indexOf('\n');
            const auto line = output.left(end);
            output.remove(0, end + 1);
            const auto document = QJsonDocument::fromJson(line);
            if (document.isObject())
                report = document.object();
        }
    });
    client.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--probe-client")});
    QVERIFY(client.waitForStarted());
    QTRY_VERIFY_WITH_TIMEOUT(!wm->windows().isEmpty(), 10000);
    auto *window = wm->windows().first();
    QCOMPARE(window->title(), QStringLiteral("BQS multi-display probe"));
    QTRY_COMPARE(report[QStringLiteral("screens")].toArray().size(), 2);
    qInfo().noquote() << "Initial Wayland outputs:" << QJsonDocument(report).toJson(QJsonDocument::Compact);

    // The settings action must be reachable through the actual launcher.
    shell->handleDesktopPress({400, 400}, Qt::RightButton);
    shell->handlePointerRelease({400, 400}, Qt::RightButton);
    bqs::shell::MenuView *menu = nullptr;
    for (const auto &layer : shell->layers()) {
        if (auto *candidate = qobject_cast<bqs::shell::MenuView *>(layer.widget))
            menu = candidate;
    }
    QVERIFY(menu);
    auto *search = menu->findChild<QLineEdit *>(QStringLiteral("searchEdit"));
    auto *applications = menu->findChild<QListView *>(QStringLiteral("appView"));
    QVERIFY(search && applications);
    search->setText(QStringLiteral("Displays"));
    QTRY_COMPARE(applications->model()->rowCount(), 1);
    QCOMPARE(applications->model()->index(0, 0).data().toString(), QStringLiteral("Displays"));
    QTest::mouseClick(applications->viewport(), Qt::LeftButton, Qt::NoModifier,
                     applications->visualRect(applications->model()->index(0, 0)).center());
    QVERIFY(shell->displaySettingsVisible());
    shell->closeDisplaySettings();

    // One actual wl_shm buffer must stay current in two independent GL contexts.
    window->setPosition({450, 150});
    window->markPlaced();
    const auto colorAt = [&](bqs::NestedWindow &target, QPoint point) {
        const auto &image = &target == &left ? leftFrame : rightFrame;
        return image.rect().contains(point) ? image.pixelColor(point) : QColor();
    };
    QTRY_COMPARE(colorAt(left, {600, 220}), QColor(QStringLiteral("#22bb44")));
    QTRY_COMPARE(colorAt(right, {60, 220}), QColor(QStringLiteral("#22bb44")));
    client.write("color #3355dd\n");
    QTRY_COMPARE(colorAt(left, {600, 220}), QColor(QStringLiteral("#3355dd")));
    QTRY_COMPARE(colorAt(right, {60, 220}), QColor(QStringLiteral("#3355dd")));
    if (!artifactDirectory.isEmpty()) {
        QVERIFY(leftFrame.save(artifactDirectory + QStringLiteral("/spanning-left.png")));
        QVERIFY(rightFrame.save(artifactDirectory + QStringLiteral("/spanning-right.png")));
    }

    compositor.handleMouseMove({700, 220});
    compositor.handleMousePress({700, 220}, Qt::LeftButton);
    compositor.handleMouseRelease({700, 220}, Qt::LeftButton, Qt::NoButton);
    QTRY_COMPARE(report[QStringLiteral("clicks")].toInt(), 1);
    const QPoint tab = window->tabRect().topLeft() + QPoint(45, window->tabRect().height() / 2);
    compositor.handleMouseMove(tab);
    compositor.handleMousePress(tab, Qt::LeftButton);
    compositor.handleMouseMove(tab + QPoint(250, 0));
    compositor.handleMouseRelease(tab + QPoint(250, 0), Qt::LeftButton, Qt::NoButton);
    QTRY_VERIFY(window->position().x() >= 640);
    client.write("report\n");
    QTRY_COMPARE(window->view()->output()->position(), QPoint(640, 0));

    client.write("fullscreen Nested-2\n");
    QTRY_VERIFY(window->isFullscreen());
    QTRY_COMPARE(window->clientRect(), QRect(640, 0, 640, 480));
    QTRY_COMPARE(window->view()->surface()->destinationSize(), QSize(640, 480));
    client.write("color #cc5522\n");
    QTRY_COMPARE(colorAt(right, {300, 220}), QColor(QStringLiteral("#cc5522")));
    client.write("color #3355dd\n");
    QTRY_COMPARE(colorAt(right, {300, 220}), QColor(QStringLiteral("#3355dd")));
    QVERIFY(colorAt(left, {300, 300}) != QColor(QStringLiteral("#3355dd")));

    // A moved, scaled monitor keeps its fullscreen window and becomes primary.
    const auto original = manager->configurations();
    auto mixed = original;
    mixed[0].primary = false;
    mixed[1].primary = true;
    mixed[1].dpi = 144;
    mixed[1].position = {-427, -100};
    QString error;
    QVERIFY2(manager->preview(mixed, &error), qPrintable(error));
    QTRY_COMPARE(window->clientRect(), QRect(-427, -100, 427, 320));
    client.write("report\n");
    const auto reportedScreen = [&](const QString &name) {
        for (const auto &screen : report[QStringLiteral("screens")].toArray()) {
            if (screen.toObject()[QStringLiteral("name")].toString() == name)
                return screen.toObject();
        }
        return QJsonObject();
    };
    QTRY_COMPARE(reportedScreen(QStringLiteral("Nested-2"))[QStringLiteral("width")].toInt(), 427);
    QTRY_COMPARE(report[QStringLiteral("windowRatio")].toDouble(), 1.5);
    qInfo().noquote() << "Mixed DPI Wayland outputs:" << QJsonDocument(report).toJson(QJsonDocument::Compact);
    QTRY_COMPARE(colorAt(right, {300, 220}), QColor(QStringLiteral("#3355dd")));
    shell->openDisplaySettings();
    QVERIFY(shell->displaySettingsVisible());
    QTRY_VERIFY(colorAt(right, {320, 240}) != QColor(QStringLiteral("#3355dd")));
    shell->closeDisplaySettings();
    QVERIFY(!manager->previewPending());
    QTRY_COMPARE(window->clientRect(), QRect(640, 0, 640, 480));

    auto single = original;
    single[1].enabled = false;
    QVERIFY2(manager->preview(single, &error), qPrintable(error));
    QTRY_VERIFY(!right.isVisible());
    QTRY_COMPARE(window->clientRect(), QRect(0, 0, 640, 480));
    client.write("report\n");
    QTRY_COMPARE(report[QStringLiteral("screens")].toArray().size(), 1);
    QVERIFY2(manager->revert(&error), qPrintable(error));
    QTRY_VERIFY(right.isVisible());
    client.write("report\n");
    QTRY_COMPARE(report[QStringLiteral("screens")].toArray().size(), 2);

    auto resized = original;
    resized[0].mode = QWaylandOutputMode({800, 600}, 60000);
    resized[1].position = {800, 0};
    QVERIFY2(manager->preview(resized, &error), qPrintable(error));
    QTRY_COMPARE(leftFrame.size(), QSize(800, 600));
    QTRY_COMPARE(reportedScreen(QStringLiteral("Nested-1"))[QStringLiteral("width")].toInt(), 800);
    QVERIFY2(manager->revert(&error), qPrintable(error));
    QTRY_COMPARE(leftFrame.size(), QSize(640, 480));
    QTRY_COMPARE(reportedScreen(QStringLiteral("Nested-1"))[QStringLiteral("width")].toInt(), 640);

    // External host resizes also update wl_output and keep the next output beside it.
    left.resize({720, 480});
    QTRY_COMPARE(manager->configurations()[0].mode.size(), QSize(720, 480));
    QTRY_COMPARE(manager->configurations()[1].position, QPoint(720, 0));
    QVERIFY2(manager->preview(original, &error), qPrintable(error));
    QVERIFY2(manager->confirm(&error), qPrintable(error));
    QTRY_COMPARE(leftFrame.size(), QSize(640, 480));

    // Save reviewable screenshots when explicitly requested by the local run.
    if (!artifactDirectory.isEmpty()) {
        left.resize({1000, 760});
        QTRY_COMPARE(leftFrame.size(), QSize(1000, 760));
        const quint64 beforeSettings = leftFrames;
        shell->openDisplaySettings();
        QTRY_VERIFY(leftFrames > beforeSettings);
        QVERIFY(leftFrame.save(artifactDirectory + QStringLiteral("/settings.png")));
        shell->closeDisplaySettings();
        QVERIFY(rightFrame.save(artifactDirectory + QStringLiteral("/secondary.png")));
    }
    right.close();
    QTRY_COMPARE(manager->displays().size(), 1);
    client.write("report\n");
    QTRY_COMPARE(report[QStringLiteral("screens")].toArray().size(), 1);
    client.terminate();
    QTRY_COMPARE(client.state(), QProcess::NotRunning);
    qInfo().noquote() << "Wayland client diagnostics:" << client.readAllStandardError();
}

int main(int argc, char **argv)
{
    const bool probe = argc > 1 && QByteArray(argv[1]) == "--probe-client";
    if (!probe) {
        // Parent framebuffer samples are in native pixels; the Wayland client
        // retains normal per-screen DPI handling.
        qputenv("QT_ENABLE_HIGHDPI_SCALING", "0");
        qputenv("BQS_NO_XWAYLAND", "1");
        bqs::shell::ShellWidget::disableBackingStoreBlits();
        QSurfaceFormat format;
        format.setRenderableType(QSurfaceFormat::OpenGL);
        format.setVersion(1, 3);
        format.setProfile(QSurfaceFormat::CompatibilityProfile);
        QSurfaceFormat::setDefaultFormat(format);
    }
    QApplication app(argc, argv);
#ifdef BQS_HAVE_STYLE
    if (!probe) {
        app.setStyle(new bqs::style::BQSStyle);
        app.setPalette(app.style()->standardPalette());
    }
#endif
    app.setQuitOnLastWindowClosed(false);
    QCoreApplication::setOrganizationName(QStringLiteral("BQS-Tests"));
    QCoreApplication::setApplicationName(QStringLiteral("MultiDisplayTest"));
    if (probe)
        return runProbe(app);
    MultiDisplayTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_multidisplay.moc"
