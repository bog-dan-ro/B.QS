#include "compositor/Compositor.hpp"
#include "platform/backend/KmsBackend.hpp"
#include "platform/backend/NestedWindow.hpp"
#include "shell/ShellWidget.hpp"
#include <vector>
#include <memory>
#include "settings/DesktopSettings.hpp"
#include "shell/applications/ApplicationIcon.hpp"
#ifdef BQS_HAVE_STYLE
#  include <bqs/style/BQSStyle.hpp>
#endif

#include <QApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QSocketNotifier>
#include <QTimer>
#include <QScreen>
#include <QSurfaceFormat>
#include <QtPlugin>

#include <csignal>
#include <algorithm>
#include <fcntl.h>
#include <unistd.h>

Q_IMPORT_PLUGIN(BqsDmabufIntegrationPlugin)

namespace {

/*!
 * BQS_STALL_MS=<n>: report every time the main thread was busy for more than
 * n milliseconds, and how often that happened at exit.
 *
 * The main thread also services libinput, so a stall that long is input left
 * sitting in the kernel for that long -- what libinput's "event processing
 * lagging behind" warning reports, but measured here from the compositor's
 * side and for every stall, not the first five (todo/INPUT_LATENCY.md).
 *
 * It measures how late a 10 ms precise timer fires, which is exactly the delay
 * any file descriptor on this thread sees.  QAbstractEventDispatcher's
 * awake()/aboutToBlock() cannot do it on the GLib dispatcher B.QS runs on:
 * both bracket g_main_context_iteration(), which does the waiting and the
 * dispatching in one call.
 */
int g_signalPipe[2] = {-1, -1};

void onTerminationSignal(int signo)
{
    const unsigned char byte = static_cast<unsigned char>(signo);
    // Async-signal-safe; a full pipe only drops a duplicate.
    [[maybe_unused]] const ssize_t written = ::write(g_signalPipe[1], &byte, 1);
}

/*!
 * Quit cleanly on SIGTERM, SIGINT and SIGHUP instead of dying where the
 * default action leaves B.QS: the event loop returns, every destructor runs
 * (the KMS backend gives the display back) and the GL stack's exit report is
 * printed.  The handler only writes to a pipe the main loop watches -- the
 * pattern Qt documents for Unix signals.  Nothing is blocked, so the clients
 * B.QS starts inherit no signal mask, and SA_RESETHAND makes a second signal
 * take the default action, so a wedged compositor still stops.
 */
void installQuitOnSignal(QObject *parent)
{
    if (::pipe2(g_signalPipe, O_CLOEXEC | O_NONBLOCK) != 0)
        return;
    auto *notifier = new QSocketNotifier(g_signalPipe[0], QSocketNotifier::Read, parent);
    QObject::connect(notifier, &QSocketNotifier::activated, notifier, [] {
        unsigned char signo = 0;
        while (::read(g_signalPipe[0], &signo, 1) == 1)
            qWarning("B.QS: signal %d, quitting", signo);
        QCoreApplication::quit();
    });

    struct sigaction action = {};
    action.sa_handler = onTerminationSignal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART | SA_RESETHAND;
    for (const int signo : {SIGTERM, SIGINT, SIGHUP})
        sigaction(signo, &action, nullptr);
}

void installStallWatch(QObject *parent)
{
    const int thresholdMs = qEnvironmentVariableIntValue("BQS_STALL_MS");
    if (thresholdMs <= 0)
        return;

    constexpr int kTickMs = 10;
    struct Watch {
        QElapsedTimer sinceTick;
        qint64 worstMs = 0;
        quint64 stalls = 0;
    };
    auto *watch = new Watch;
    auto *timer = new QTimer(parent);
    timer->setTimerType(Qt::PreciseTimer);
    timer->setInterval(kTickMs);
    QObject::connect(timer, &QTimer::timeout, timer, [watch, thresholdMs] {
        const qint64 lateMs = watch->sinceTick.isValid() ? watch->sinceTick.elapsed() - kTickMs : 0;
        watch->sinceTick.start();
        if (lateMs <= thresholdMs)
            return;
        ++watch->stalls;
        watch->worstMs = qMax(watch->worstMs, lateMs);
        qWarning("B.QS stall: the main thread was busy for about %lld ms", lateMs);
    });
    QObject::connect(timer, &QObject::destroyed, [watch, thresholdMs] {
        qWarning("B.QS stalls over %d ms: %llu, the worst %lld ms", thresholdMs,
                 static_cast<unsigned long long>(watch->stalls), watch->worstMs);
        delete watch;
    });
    timer->start();
}

//! The nested output, when nothing else decides it.
constexpr int kPreferredWidth = 1280;
constexpr int kPreferredHeight = 800;

/*!
 * Pick a size for the nested output.
 *
 * It has to fit the screen B.QS is nested in. An output larger than the display
 * is not merely cropped: everything B.QS docks to an edge - the Deskbar, most
 * obviously - ends up beyond the visible area, and the driver may refuse to
 * draw into a framebuffer bigger than its scanout.
 */
QSize parseSize(const QString &requested)
{
    if (requested.isEmpty())
        return {};

    const QStringList parts = requested.split(QLatin1Char('x'), Qt::SkipEmptyParts);
    if (parts.size() == 2) {
        const QSize size(parts.at(0).toInt(), parts.at(1).toInt());
        if (!size.isEmpty())
            return size;
    }
    qWarning("Ignoring --size %s; expected WIDTHxHEIGHT", qPrintable(requested));
    return {};
}

QSize nestedOutputSize(const QSize &requested)
{
    if (!requested.isEmpty())
        return requested;

    QSize size(kPreferredWidth, kPreferredHeight);
    if (const QScreen *screen = QGuiApplication::primaryScreen())
        size = size.boundedTo(screen->availableGeometry().size());
    return size;
}

} // namespace

int main(int argc, char *argv[])
{
    qputenv("XDG_CURRENT_DESKTOP", "BQS");
    // Before any widget exists: Qt reads these switches once, on first use.
    bqs::shell::ShellWidget::disableBackingStoreBlits();

    QSurfaceFormat format;
    format.setRenderableType(QSurfaceFormat::OpenGL);
    format.setVersion(1, 3);
    format.setProfile(QSurfaceFormat::CompatibilityProfile);
    format.setDepthBufferSize(0);
    format.setStencilBufferSize(0);
    format.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    QSurfaceFormat::setDefaultFormat(format);

    // QApplication rather than QGuiApplication: the shell is a Qt Widgets tree
    // that B.QS renders into its own compositor layers.
    QApplication app(argc, argv);
#ifdef BQS_HAVE_STYLE
    app.setStyle(new bqs::style::BQSStyle);
    app.setPalette(app.style()->standardPalette());
#endif
    QCoreApplication::setOrganizationName(QStringLiteral("BQS"));
    QCoreApplication::setApplicationName(QStringLiteral("B.QS"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    bqs::shell::configureApplicationIconTheme(bqs::settings::DesktopSettings::load().iconTheme);
    installQuitOnSignal(&app);
    installStallWatch(&app);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("B.QS - a BeOS-inspired Wayland compositor and desktop shell"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption sizeOption(
            QStringLiteral("size"),
            QStringLiteral("Output size, for example 1024x768. Nested: as much of the screen as fits. "
                           "On DRM/KMS: the mode to set, defaulting to the connector's preferred one."),
            QStringLiteral("WIDTHxHEIGHT"));
    parser.addOption(sizeOption);
    const QCommandLineOption kmsOption(
            QStringLiteral("kms"),
            QStringLiteral("Drive the connected DRM/KMS displays directly instead of nesting in another session."));
    parser.addOption(kmsOption);
    const QCommandLineOption deviceOption(QStringLiteral("device"),
                                          QStringLiteral("The DRM device to drive with --kms."), QStringLiteral("PATH"),
                                          QStringLiteral("/dev/dri/card0"));
    parser.addOption(deviceOption);
    const QCommandLineOption outputsOption(QStringLiteral("outputs"),
            QStringLiteral("Number of nested displays (1–8), each in its own window."), QStringLiteral("COUNT"), QStringLiteral("1"));
    parser.addOption(outputsOption);
    const QCommandLineOption settingsOption(QStringLiteral("display-settings"),
            QStringLiteral("Open display settings at startup."));
    parser.addOption(settingsOption);
    // QWaylandCompositor reads this one itself; it is declared so that --help
    // lists it and an unknown-option error does not fire.
    const QCommandLineOption socketOption(QStringLiteral("wayland-socket-name"),
                                          QStringLiteral("Name of the Wayland socket to serve on."),
                                          QStringLiteral("NAME"));
    parser.addOption(socketOption);
    parser.process(app);

    bqs::Compositor compositor;
    QObject::connect(&compositor, &bqs::Compositor::quitRequested, &app, &QApplication::quit);
    const QSize requestedSize = parseSize(parser.value(sizeOption));

    if (parser.isSet(settingsOption))
        qputenv("BQS_OPEN_DISPLAY_SETTINGS", "1");
    if (parser.isSet(kmsOption)) {
        bqs::KmsBackend backend(&compositor);
        if (!backend.start(parser.value(deviceOption), requestedSize))
            return 1;
        compositor.startSessionServices();
        return app.exec();
    }

    bool validCount = false;
    const int count = parser.value(outputsOption).toInt(&validCount);
    if (!validCount || count < 1 || count > 8) {
        qCritical("--outputs must be between 1 and 8");
        return 1;
    }
    std::vector<std::unique_ptr<bqs::NestedWindow>> windows;
    const QSize size = nestedOutputSize(requestedSize);
    for (int index = 0; index < count; ++index) {
        const QString id = QStringLiteral("Nested-%1").arg(index + 1);
        auto window = std::make_unique<bqs::NestedWindow>(&compositor, id);
        window->resize(size);
        window->setTitle(QStringLiteral("B.QS — %1").arg(id));
        const QWaylandOutputMode mode(size * window->devicePixelRatio(), 60000);
        QList<QWaylandOutputMode> modes = {mode};
        for (const QSize preset : {QSize(640, 480), QSize(800, 600), QSize(1024, 768), QSize(1280, 720),
                                  QSize(1280, 800), QSize(1920, 1080)}) {
            const QWaylandOutputMode candidate(preset, 60000);
            if (!modes.contains(candidate))
                modes.append(candidate);
        }
        compositor.addOutput({{id, mode, {index * mode.size().width(), 0}, 96, true, index == 0},
                              QStringLiteral("Nested development display"), {}, modes, true}, window.get());
        windows.push_back(std::move(window));
    }
    compositor.displayManager()->setApplyHandler([&](const auto &configurations, QString *) {
        for (const auto &c : configurations) {
            const auto found = std::find_if(windows.begin(), windows.end(), [&](const auto &w) {
                return w->outputId() == c.id;
            });
            if (found == windows.end())
                return false;
            (*found)->applyConfiguration(c);
        }
        return true;
    });
    for (const auto &window : windows)
        window->show();
    QTimer::singleShot(0, &compositor, [&] {
        QString error;
        if (!compositor.displayManager()->restoreSaved(&error))
            qInfo().noquote() << "B.QS uses the default display layout:" << error;
    });
    compositor.startSessionServices();

    return app.exec();
}
