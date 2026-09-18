#include "compositor/Compositor.hpp"
#include "platform/backend/NestedWindow.hpp"

#include <QGuiApplication>
#include <QSurfaceFormat>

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

    QGuiApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("B.QS"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));

    bqs::Compositor compositor;
    bqs::NestedWindow window(&compositor);
    compositor.setWindow(&window);

    window.resize(1280, 800);
    window.setTitle(QStringLiteral("B.QS — nested Wayland compositor"));
    window.show();

    return app.exec();
}
