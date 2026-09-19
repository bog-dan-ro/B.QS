#pragma once

#include <QByteArray>
#include <QList>
#include <QSize>

namespace bqs::platform {

//! One plane of a dma-buf as the client described it.
struct DmabufPlane
{
    int fd = -1;
    quint32 offset = 0;
    quint32 stride = 0;
};

//! A complete dma-buf handed over by a client.
struct DmabufDescription
{
    QSize size;
    quint32 format = 0;
    quint32 flags = 0;
    quint64 modifier = 0;
    bool modifierSet = false;
    int planeCount = 0;
    DmabufPlane planes[4];

    //! The client asked for the buffer to be sampled bottom up.
    bool yInverted() const;
};

struct DmabufFormat
{
    quint32 format = 0;
    quint64 modifier = 0;
};

/*!
 * Importing a client's dma-buf as an OpenGL texture.
 *
 * This is the zero-copy path: the client's GPU buffer is handed to EGL as an
 * EGLImage and bound to a texture name, so composition samples the very memory
 * the client rendered into. Everything is resolved at run time through
 * eglGetProcAddress, so a platform without \c EGL_EXT_image_dma_buf_import
 * simply reports no formats and B.QS keeps to shared memory.
 */
class DmabufImporter
{
public:
    //! True when this platform can import dma-bufs at all.
    static bool isSupported();

    /*!
     * The format and modifier pairs that can be imported.
     *
     * A client needs this list to allocate a buffer the compositor can read.
     * When the platform cannot enumerate modifiers, the common formats are
     * offered with the "let the driver choose" modifier.
     */
    static QList<DmabufFormat> supportedFormats();

    /*!
     * Attach \a description to the texture name \a textureId, bound to \a target,
     * which is left bound. Returns the EGLImage on success, or nullptr; the
     * caller owns it and releases it with destroyImage().
     *
     * \a target is GL_TEXTURE_2D or GL_TEXTURE_RECTANGLE: Mesa creates every
     * imported dma-buf as a RECT resource on a driver without non-power-of-two
     * textures, and binding one to GL_TEXTURE_2D fails.
     */
    static void *createTexture(const DmabufDescription &description, unsigned int textureId,
                               unsigned int target);
    static void destroyImage(void *image);

    /*!
     * The DRM render node this EGL display draws on, for instance
     * "/dev/dri/renderD128", or empty when it cannot be established.
     *
     * A client needs it to know which GPU to allocate its buffers on; without
     * it Mesa gives up on the accelerated path entirely.
     */
    static QByteArray drmRenderNode();
};

} // namespace bqs::platform
