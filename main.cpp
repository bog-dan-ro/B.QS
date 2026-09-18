#include "compositor/Compositor.hpp"
#include "platform/backend/NestedWindow.hpp"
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
QSize nestedOutputSize(const QString &requested)
{
    if (!requested.isEmpty()) {
        const QStringList parts = requested.split(QLatin1Char('x'), Qt::SkipEmptyParts);
        if (parts.size() == 2) {
            const QSize size(parts.at(0).toInt(), parts.at(1).toInt());
            if (!size.isEmpty())
                return size;
        }
        qWarning("Ignoring --size %s; expected WIDTHxHEIGHT", qPrintable(requested));
    }

    QSize size(kPreferredWidth, kPreferredHeight);
    if (const QScreen *screen = QGuiApplication::primaryScreen())
        size = size.boundedTo(screen->availableGeometry().size());
    return size;
}

} // namespace

int main(int argc, char *argv[])
{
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
    QCoreApplication::setApplicationName(QStringLiteral("B.QS"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("B.QS - a BeOS-inspired Wayland compositor and desktop shell"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption sizeOption(
        QStringLiteral("size"),
        QStringLiteral("Size of the nested output, for example 1024x768. Defaults to as much of "
                       "the screen as fits."),
        QStringLiteral("WIDTHxHEIGHT"));
    parser.addOption(sizeOption);
    // QWaylandCompositor reads this one itself; it is declared so that --help
    // lists it and an unknown-option error does not fire.
    const QCommandLineOption socketOption(QStringLiteral("wayland-socket-name"),
                                          QStringLiteral("Name of the Wayland socket to serve on."),
                                          QStringLiteral("NAME"));
    parser.addOption(socketOption);
    parser.process(app);

    bqs::Compositor compositor;
    bqs::NestedWindow window(&compositor);
    compositor.setWindow(&window);
    QObject::connect(&compositor, &bqs::Compositor::quitRequested, &app, &QApplication::quit);

    window.resize(nestedOutputSize(parser.value(sizeOption)));
    window.setTitle(QStringLiteral("B.QS — nested Wayland compositor"));
    window.show();

    return app.exec();
}
