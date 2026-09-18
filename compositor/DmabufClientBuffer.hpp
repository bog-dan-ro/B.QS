#pragma once

#include "platform/DmabufImport.hpp"

#include <QtWaylandCompositor/private/qwlclientbuffer_p.h>
#include <QtWaylandCompositor/private/qwlclientbufferintegration_p.h>

class QOpenGLTexture;

namespace bqs {

/*!
 * An imported dma-buf, as Qt's surface machinery understands a client buffer.
 *
 * \warning This is the one place B.QS uses Qt private API. Qt's compositor
 * resolves an attached \c wl_buffer through \c QtWayland::BufferManager, which
 * only knows shared memory and whatever client buffer integrations were loaded,
 * and the only integration Qt ships needs an EGL extension Mesa has removed. A
 * buffer integration of our own is the sole way to make \c QWaylandSurface,
 * \c QWaylandView and \c QWaylandBufferRef work for accelerated clients. It ties
 * B.QS to a Qt patch version; the DRM/KMS backend will be free of it because it
 * will own the presentation path outright.
 */
class DmabufClientBuffer : public QtWayland::ClientBuffer
{
public:
    DmabufClientBuffer(struct ::wl_resource *bufferResource,
                       const platform::DmabufDescription *description);
    ~DmabufClientBuffer() override;

    QSize size() const override;
    QWaylandSurface::Origin origin() const override;
    QOpenGLTexture *toOpenGlTexture(int plane = 0) override;

private:
    const platform::DmabufDescription *m_description = nullptr;
    QOpenGLTexture *m_texture = nullptr;
    void *m_image = nullptr;
};

//! Recognises the buffers LinuxDmabuf created and nothing else.
class DmabufClientBufferIntegration : public QtWayland::ClientBufferIntegration
{
public:
    void initializeHardware(struct ::wl_display *display) override;
    QtWayland::ClientBuffer *createBufferFor(struct ::wl_resource *buffer) override;
};

} // namespace bqs
