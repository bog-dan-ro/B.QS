#pragma once

#include <QtWaylandCompositor/private/qwlclientbufferintegrationplugin_p.h>

namespace bqs {

/*!
 * Hands B.QS's dma-buf client buffer integration to Qt.
 *
 * Qt only takes a client buffer integration from a plugin selected by
 * \c QT_WAYLAND_CLIENT_BUFFER_INTEGRATION, so B.QS registers itself as one. The
 * plugin is static and lives inside the executable, so there is nothing to
 * install and nothing to find at run time.
 */
class BqsDmabufIntegrationPlugin final : public QtWayland::ClientBufferIntegrationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(
        IID "org.qt-project.Qt.WaylandCompositor.QtWaylandClientBufferIntegrationFactoryInterface.5.3"
        FILE "bqs-dmabuf.json")

public:
    QtWayland::ClientBufferIntegration *create(const QString &key, const QStringList &paramList) override;
};

} // namespace bqs
