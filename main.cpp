#include "compositor/Compositor.hpp"
#include "platform/backend/KmsBackend.hpp"
#include "platform/backend/NestedWindow.hpp"
#include "shell/applications/ApplicationIcon.hpp"
#ifdef BQS_HAVE_STYLE
#  include <bqs/style/BQSStyle.hpp>
#endif

#include <QApplication>
#include <QCommandLineParser>
#include <QScreen>
#include <QSurfaceFormat>
#include <QtPlugin>

Q_IMPORT_PLUGIN(BqsDmabufIntegrationPlugin)

namespace {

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
    QFont defaultFont(QStringLiteral("Noto Sans"), 11);
    defaultFont.setStyleHint(QFont::SansSerif);
    app.setFont(defaultFont);
    QCoreApplication::setOrganizationName(QStringLiteral("BQS"));
    QCoreApplication::setApplicationName(QStringLiteral("B.QS"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    bqs::shell::configureApplicationIconTheme();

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
            QStringLiteral("Drive a DRM/KMS output directly instead of nesting in another session."));
    parser.addOption(kmsOption);
    const QCommandLineOption deviceOption(QStringLiteral("device"),
                                          QStringLiteral("The DRM device to drive with --kms."), QStringLiteral("PATH"),
                                          QStringLiteral("/dev/dri/card0"));
    parser.addOption(deviceOption);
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

    if (parser.isSet(kmsOption)) {
        bqs::KmsBackend backend(&compositor);
        if (!backend.start(parser.value(deviceOption), requestedSize))
            return 1;
        return app.exec();
    }

    bqs::NestedWindow window(&compositor);
    compositor.setWindow(&window);

    window.resize(nestedOutputSize(requestedSize));
    window.setTitle(QStringLiteral("B.QS — nested Wayland compositor"));
    window.show();

    return app.exec();
}
