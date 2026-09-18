#include "compositor/Compositor.hpp"
#include "platform/backend/NestedWindow.hpp"
#ifdef BQS_HAVE_STYLE
#  include <bqs/style/BQSStyle.hpp>
#endif

#include <QApplication>
#include <QSurfaceFormat>
#include <QtPlugin>

Q_IMPORT_PLUGIN(BqsDmabufIntegrationPlugin)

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

    bqs::Compositor compositor;
    bqs::NestedWindow window(&compositor);
    compositor.setWindow(&window);
    QObject::connect(&compositor, &bqs::Compositor::quitRequested, &app, &QApplication::quit);

    window.resize(1280, 800);
    window.setTitle(QStringLiteral("B.QS — nested Wayland compositor"));
    window.show();

    return app.exec();
}
