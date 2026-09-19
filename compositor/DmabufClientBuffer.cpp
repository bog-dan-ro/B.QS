#include "compositor/DmabufClientBuffer.hpp"
#include <QtCore/QDebug>

#include "compositor/LinuxDmabuf.hpp"

#include <QDebug>
#include <QOpenGLTexture>

namespace bqs {

DmabufClientBuffer::DmabufClientBuffer(struct ::wl_resource *bufferResource,
                                       const platform::DmabufDescription *description)
    : QtWayland::ClientBuffer(bufferResource), m_description(description)
{
}

DmabufClientBuffer::~DmabufClientBuffer()
{
    platform::DmabufImporter::destroyImage(m_image);
    delete m_texture;
}

QSize DmabufClientBuffer::size() const
{
    return m_description ? m_description->size : QSize();
}

QWaylandSurface::Origin DmabufClientBuffer::origin() const
{
    if (m_description && m_description->yInverted())
        return QWaylandSurface::OriginBottomLeft;
    return QWaylandSurface::OriginTopLeft;
}

QOpenGLTexture *DmabufClientBuffer::toOpenGlTexture(int plane)
{
    Q_UNUSED(plane);

    if (!m_description)
        return nullptr;

    if (!m_texture) {
        m_texture = new QOpenGLTexture(QOpenGLTexture::Target2D);
        m_texture->create();
    }

    // The EGLImage is bound once: it is a view of the client's buffer, so the
    // client rendering into it needs no further work from the compositor.
    if (!m_image) {
        m_image = platform::DmabufImporter::createTexture(*m_description, m_texture->textureId());
        if (!m_image)
            return nullptr;
    }

    m_textureDirty = false;
    return m_texture;
}

void DmabufClientBufferIntegration::initializeHardware(struct ::wl_display *display)
{
    Q_UNUSED(display);
    qWarning("BQSDIAG: initializeHardware() entered");
    // The protocol object and the EGL import are set up by LinuxDmabuf; this
    // integration only has to recognise the buffers it produced.
}

QtWayland::ClientBuffer *DmabufClientBufferIntegration::createBufferFor(struct ::wl_resource *buffer)
{
    const platform::DmabufDescription *description = LinuxDmabuf::descriptionFor(buffer);
    qWarning("BQSDIAG: createBufferFor(%p) description=%p", (void *)buffer,
             (const void *)description);
    if (!description)
        return nullptr;

    return new DmabufClientBuffer(buffer, description);
}

} // namespace bqs
