#pragma once

#include "renderer/DrawPrimitives.hpp"
#include "renderer/RendererCaps.hpp"

#include <QColor>
#include <QHash>
#include <QRect>
#include <QRectF>
#include <QRegion>
#include <QSize>
#include <QVarLengthArray>
#include <QtGui/qopengl.h>

#include <vector>

class QImage;
class QWaylandBufferRef;

namespace bqs {

class SurfaceView;

/*!
 * The final compositor renderer: fixed-function OpenGL 1.3, no shaders.
 *
 * Every entry point it uses is OpenGL 1.1 core, called directly rather than
 * through a Qt function table, so the renderer works under whatever context is
 * current - the nested backend's or the DRM/KMS backend's own EGL one.
 *
 * The API is deliberately tiny - solid rectangles, cached images, client
 * surfaces and a scissor clip. Everything that decides \e what to draw lives in
 * the window manager, the shell and the decoration code; this class only knows
 * how to put a quad on the screen, how to keep a texture cache in step with its
 * source, and how to confine a frame to the region that actually changed.
 *
 * A frame is bounded by a repaint region. Every draw is issued once per damage
 * rectangle it intersects, with the scissor set to that rectangle, so a static
 * desktop costs nothing and a blinking cursor costs a few hundred pixels.
 */
class Gl13Renderer final
{
public:
    Gl13Renderer() = default;
    ~Gl13Renderer();

    bool initialize();
    //! Release textures while the backend still has this renderer's context current.
    void releaseResources();
    const RendererCaps &caps() const;
    /*!
     * Record the buffer age the platform reported, once.
     *
     * The age is 0 before anything has been presented, so it cannot be probed
     * while the context is being set up; the compositor reports it after the
     * first few frames instead.
     */
    void noteBufferAge(int age);

    /*!
     * \a repaint is the region this frame is allowed to touch, in logical
     * output coordinates. An empty region draws nothing.
     */
    /*!
     * \a clearBackdrop false when the caller will cover every repainted pixel
     * itself -- a fullscreen client.  The backdrop clear is not free on this
     * hardware: a colour clear arms the fast-clear tag plane, which the first
     * draw then has to materialize.
     */
    void beginFrame(const QSize &logicalSize, qreal devicePixelRatio, const QColor &clearColor,
                    const QRegion &repaint, bool clearBackdrop = true, const QPoint &origin = {},
                    const QSize &pixelSize = {});
    void endFrame();
    /*!
     * The \a pixelSize pixels at the framebuffer's origin, top row first.
     * Call after drawing and before the swap: a screenshot, not a hot path.
     */
    QImage readPixels(const QSize &pixelSize);

    void setClip(const QRect &rect);
    QRect clip() const { return m_clip; }
    void clearClip();

    void drawSolidRect(const QRect &rect, const QColor &color);
    /*!
     * Fill several rectangles in one draw.
     *
     * Every glEnd() on this hardware is a command stream of its own, packed by
     * the CPU and handed to the kernel, so a window frame drawn as its twenty
     * separate coloured strips costs twenty submissions. Fixed-function OpenGL
     * takes a colour per vertex, so the whole frame is one block of quads.
     */
    void drawSolidRects(const ColoredRectList &rects);

    /*!
     * Draw a cached image. \a key identifies the cache entry and \a revision
     * tells the renderer when the pixels behind that key changed.
     *
     * \a revisionDamage, in image pixels, is what changed from revision - 1;
     * when the cache holds exactly that revision only those pixels are
     * uploaded. Empty means unknown, and the image is uploaded whole.
     *
     * \a source, in image pixels, draws only that part of the image into
     * \a rect; empty draws all of it.
     */
    void drawImage(const void *key, const QImage &image, quint64 revision, const QRect &rect,
                   const QRegion &revisionDamage = QRegion(), const QRectF &source = QRectF());

    //! Latch the client's newest buffer and upload its damage. Once per frame.
    void syncSurface(SurfaceView *view);
    /*!
     * Draw a client surface into \a rect.
     *
     * \a source is the part of the buffer to sample, in buffer pixels, which is
     * what a client using wp_viewport asks for; an empty rectangle means all of
     * it.
     */
    bool drawSurface(SurfaceView *view, const QRect &rect, const QRectF &source = QRectF());

private:
    struct Texture
    {
        GLuint id = 0;
        //! The part of the texture that carries content.
        QSize contentSize;
        //! The texture's own size, rounded up to a power of two when needed.
        QSize allocatedSize;
        quint64 revision = 0;
        quint64 viewId = 0;
        //! Client pixels that changed but were cropped away, so not uploaded yet.
        QRegion stale;
        bool ready = false;
        bool originTopLeft = true;
        bool smooth = false;
        //! False for a texture imported from a client, which B.QS must not free.
        bool owned = true;
        /*!
         * GL_TEXTURE_2D, or GL_TEXTURE_RECTANGLE for an imported buffer on a
         * driver without non-power-of-two textures: Mesa creates every imported
         * dma-buf as a RECT resource there (dri_screen.c picks the target from
         * caps.npot_textures), and binding one to GL_TEXTURE_2D is an error.
         * A rectangle texture also takes UNNORMALISED coordinates.
         */
        GLenum target = GL_TEXTURE_2D;
        /*!
         * The EGLImage a dma-buf import is bound to, or null. It is a view of
         * the client's buffer, so B.QS frees the image but never its memory.
         */
        void *image = nullptr;
        quint64 lastUsedFrame = 0;
    };

    using PassList = QVarLengthArray<QRect, 8>;

    Texture &textureFor(const void *key);
    QSize allocationSizeFor(const QSize &contentSize) const;
    void allocate(Texture &texture, const QSize &contentSize, bool smooth);
    bool needsAllocation(const Texture &texture, const QSize &contentSize, bool smooth) const;
    void uploadImage(Texture &texture, const QImage &source, bool smooth, const QRegion &damage);
    void uploadRegion(Texture &texture, const QImage &source, const QRegion &region);
    //! Adopt a client's GPU buffer as a texture, without copying it.
    bool importBuffer(Texture &texture, const QWaylandBufferRef &buffer);
    void drawTexturedQuad(const Texture &texture, const QRect &rect, const QRectF &source = QRectF());
    void drawTexturedQuad(const Texture &texture, const QRect &rect, const QRectF &source,
                          const PassList &scissors);
    //! The scissor rectangles a draw into \a target has to be repeated for.
    PassList passes(const QRect &target) const;
    void setScissor(const QRect &rect);
    void setTexturingEnabled(bool enabled, GLenum target = GL_TEXTURE_2D);
    void destroyTexture(Texture &texture);
    void collectGarbage();

    RendererCaps m_caps;
    QHash<const void *, Texture> m_textures;
    QSize m_logicalSize;
    QPoint m_origin;
    qreal m_devicePixelRatio = 1.0;
    QRegion m_repaint;
    QRect m_clip;
    quint64 m_frameIndex = 0;
    bool m_initialized = false;
    bool m_clearWithQuad = false;
    bool m_texturingEnabled = false;
    GLenum m_texturingTarget = GL_TEXTURE_2D;
    bool m_scissorEnabled = false;
    bool m_bufferAgeNoted = false;
    //! Converted texels of the rectangle being uploaded; kept between uploads.
    std::vector<quint32> m_uploadScratch;
};

} // namespace bqs
