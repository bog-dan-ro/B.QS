#pragma once

#include <QColor>
#include <QHash>
#include <QRect>
#include <QSize>
#include <QtGui/qopengl.h>

class QImage;
class QOpenGLFunctions_1_3;

namespace bqs {

class SurfaceView;

/*!
 * The final compositor renderer: fixed-function OpenGL 1.3, no shaders.
 *
 * The API is deliberately tiny — solid rectangles, cached images, client
 * surfaces and a scissor clip. Everything that decides \e what to draw lives in
 * the window manager and the decoration code; this class only knows how to put
 * a quad on the screen and how to keep a texture cache in step with its source.
 */
class Gl13Renderer final
{
public:
    Gl13Renderer() = default;
    ~Gl13Renderer();

    bool initialize();

    void beginFrame(const QSize &logicalSize, qreal devicePixelRatio, const QColor &clearColor);
    void endFrame();

    void setClip(const QRect &rect);
    void clearClip();

    void drawSolidRect(const QRect &rect, const QColor &color);

    /*!
     * Draw a cached image. \a key identifies the cache entry and \a revision
     * tells the renderer when the pixels behind that key changed.
     */
    void drawImage(const void *key, const QImage &image, quint64 revision, const QRect &rect);

    //! Latch the client's newest buffer and upload it. Once per frame per view.
    void syncSurface(SurfaceView *view);
    void drawSurface(SurfaceView *view, const QRect &rect);

private:
    struct Texture
    {
        GLuint id = 0;
        QSize size;
        quint64 revision = 0;
        bool ready = false;
        bool originTopLeft = true;
        quint64 lastUsedFrame = 0;
    };

    Texture &textureFor(const void *key);
    void uploadImage(Texture &texture, const QImage &image, bool smooth);
    void drawTexturedQuad(const Texture &texture, const QRect &rect);
    void setTexturingEnabled(bool enabled);
    void destroyTexture(Texture &texture);
    void collectGarbage();

    QOpenGLFunctions_1_3 *m_gl = nullptr;
    QHash<const void *, Texture> m_textures;
    QSize m_logicalSize;
    qreal m_devicePixelRatio = 1.0;
    quint64 m_frameIndex = 0;
    bool m_texturingEnabled = false;
    bool m_clipEnabled = false;
};

} // namespace bqs
