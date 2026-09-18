#pragma once

#include "platform/DmabufImport.hpp"

#include <QWaylandCompositorExtension>

#include "qwayland-server-linux-dmabuf-v1.h"

namespace bqs {

/*!
 * \c zwp_linux_dmabuf_v1, implemented by B.QS itself.
 *
 * Qt's compositor can only take an accelerated client buffer through
 * \c EGL_WL_bind_wayland_display, which Mesa removed along with \c wl_drm, so on
 * a current Mesa there is no accelerated path at all unless the compositor
 * speaks linux-dmabuf. B.QS therefore implements the protocol, hands the
 * resulting \c wl_buffer to a client buffer integration of its own, and imports
 * it as an EGLImage - the zero-copy path the README asks for.
 *
 * Version 4 is advertised. The feedback interface it introduces is not
 * optional in practice: it is how a client learns which DRM device to allocate
 * its buffers on, and Mesa abandons the accelerated path without it now that
 * \c wl_drm is gone. Older bindings still get the plain format and modifier
 * events.
 */
class LinuxDmabuf : public QWaylandCompositorExtensionTemplate<LinuxDmabuf>,
                    public QtWaylandServer::zwp_linux_dmabuf_v1
{
    Q_OBJECT

public:
    explicit LinuxDmabuf(QWaylandCompositor *compositor);

    void initialize() override;

    static const struct wl_interface *interface();
    static QByteArray interfaceName();

    //! True when \a resource is a wl_buffer this extension created.
    static bool ownsBuffer(struct ::wl_resource *resource);
    //! The dma-buf behind a wl_buffer this extension created, or nullptr.
    static const platform::DmabufDescription *descriptionFor(struct ::wl_resource *resource);

protected:
    void zwp_linux_dmabuf_v1_bind_resource(Resource *resource) override;
    void zwp_linux_dmabuf_v1_destroy(Resource *resource) override;
    void zwp_linux_dmabuf_v1_create_params(Resource *resource, uint32_t params_id) override;
    void zwp_linux_dmabuf_v1_get_default_feedback(Resource *resource, uint32_t id) override;
    void zwp_linux_dmabuf_v1_get_surface_feedback(Resource *resource, uint32_t id,
                                                  struct ::wl_resource *surface) override;

private:
    void sendFeedback(struct ::wl_client *client, uint32_t id, int version);

    QList<platform::DmabufFormat> m_formats;
    QByteArray m_mainDevice;
    int m_formatTableFd = -1;
    int m_formatTableSize = 0;
};

} // namespace bqs
