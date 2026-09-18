#include "renderer/Gl13Renderer.hpp"

#include "compositor/SurfaceView.hpp"

#include <QDebug>
#include <QImage>
#include <QtMath>
#include <QOpenGLContext>
#include <QOpenGLFunctions_1_3>
#include <QOpenGLVersionFunctionsFactory>
#include <QWaylandBufferRef>
#include <QWaylandSurface>

namespace bqs {
namespace {

//! Textures untouched for this many frames are dropped.
constexpr quint64 kTextureGracePeriod = 2;

} // namespace

Gl13Renderer::~Gl13Renderer()
{
    if (!m_gl || !QOpenGLContext::currentContext())
        return;

    for (Texture &texture : m_textures)
        destroyTexture(texture);
}

bool Gl13Renderer::initialize()
{
    QOpenGLContext *context = QOpenGLContext::currentContext();
    if (!context || context->isOpenGLES()) {
        qCritical() << "B.QS requires desktop OpenGL 1.3 compatibility support";
        return false;
    }

    const QSurfaceFormat format = context->format();
    if (format.version() < qMakePair(1, 3)) {
        qCritical() << "B.QS requires OpenGL 1.3; obtained" << format.majorVersion() << format.minorVersion();
        return false;
    }

    m_gl = QOpenGLVersionFunctionsFactory::get<QOpenGLFunctions_1_3>(context);
    if (!m_gl) {
        qCritical() << "Failed to resolve the OpenGL 1.3 compatibility API";
        return false;
    }

    m_gl->glDisable(GL_DEPTH_TEST);
    m_gl->glDisable(GL_CULL_FACE);
    m_gl->glDisable(GL_TEXTURE_2D);
    m_gl->glEnable(GL_BLEND);
    m_gl->glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    m_texturingEnabled = false;

    qInfo().noquote() << "B.QS renderer:" << reinterpret_cast<const char *>(m_gl->glGetString(GL_RENDERER));
    qInfo().noquote() << "B.QS OpenGL:" << reinterpret_cast<const char *>(m_gl->glGetString(GL_VERSION));
    return true;
}

void Gl13Renderer::beginFrame(const QSize &logicalSize, qreal devicePixelRatio, const QColor &clearColor)
{
    if (!m_gl)
        return;

    ++m_frameIndex;
    m_logicalSize = logicalSize;
    m_devicePixelRatio = devicePixelRatio;

    const QSize framebufferSize = (QSizeF(logicalSize) * devicePixelRatio).toSize();
    clearClip();
    m_gl->glViewport(0, 0, framebufferSize.width(), framebufferSize.height());
    m_gl->glClearColor(clearColor.redF(), clearColor.greenF(), clearColor.blueF(), 1.0F);
    m_gl->glClear(GL_COLOR_BUFFER_BIT);

    m_gl->glMatrixMode(GL_PROJECTION);
    m_gl->glLoadIdentity();
    m_gl->glOrtho(0.0, logicalSize.width(), logicalSize.height(), 0.0, -1.0, 1.0);
    m_gl->glMatrixMode(GL_MODELVIEW);
    m_gl->glLoadIdentity();
}

void Gl13Renderer::endFrame()
{
    if (!m_gl)
        return;

    clearClip();
    setTexturingEnabled(false);
    m_gl->glBindTexture(GL_TEXTURE_2D, 0);
    collectGarbage();
}

void Gl13Renderer::setClip(const QRect &rect)
{
    if (!m_gl)
        return;

    if (!m_clipEnabled) {
        m_gl->glEnable(GL_SCISSOR_TEST);
        m_clipEnabled = true;
    }

    // Scissor coordinates are physical pixels measured from the bottom left. A
    // clip is rounded outwards: rounding it to the nearest pixel would shave a
    // column off the content at fractional scale factors and leave a seam.
    const qreal scale = m_devicePixelRatio;
    const int left = qFloor(rect.x() * scale);
    const int right = qCeil((rect.x() + rect.width()) * scale);
    const int bottom = qFloor((m_logicalSize.height() - rect.y() - rect.height()) * scale);
    const int top = qCeil((m_logicalSize.height() - rect.y()) * scale);
    m_gl->glScissor(left, bottom, right - left, top - bottom);
}

void Gl13Renderer::clearClip()
{
    if (!m_gl || !m_clipEnabled)
        return;

    m_gl->glDisable(GL_SCISSOR_TEST);
    m_clipEnabled = false;
}

void Gl13Renderer::drawSolidRect(const QRect &rect, const QColor &color)
{
    if (!m_gl || rect.isEmpty())
        return;

    setTexturingEnabled(false);
    m_gl->glColor4f(color.redF(), color.greenF(), color.blueF(), color.alphaF());
    m_gl->glBegin(GL_QUADS);
    m_gl->glVertex2f(rect.left(), rect.top());
    m_gl->glVertex2f(rect.right() + 1, rect.top());
    m_gl->glVertex2f(rect.right() + 1, rect.bottom() + 1);
    m_gl->glVertex2f(rect.left(), rect.bottom() + 1);
    m_gl->glEnd();
}

void Gl13Renderer::drawImage(const void *key, const QImage &image, quint64 revision, const QRect &rect)
{
    if (!m_gl || rect.isEmpty() || image.isNull())
        return;

    Texture &texture = textureFor(key);
    if (!texture.ready || texture.revision != revision) {
        uploadImage(texture, image, true);
        texture.revision = revision;
    }

    if (texture.ready)
        drawTexturedQuad(texture, rect);
}

void Gl13Renderer::syncSurface(SurfaceView *view)
{
    if (!m_gl || !view)
        return;

    Texture &texture = textureFor(view);
    if (!view->advance())
        return;

    const QWaylandBufferRef buffer = view->currentBuffer();
    if (!buffer.hasContent()) {
        destroyTexture(texture);
        return;
    }
    if (!buffer.isSharedMemory()) {
        // dma-buf/EGLImage import is Phase 5.
        qWarning() << "B.QS rejected a non-wl_shm client buffer";
        destroyTexture(texture);
        return;
    }

    const QImage image = buffer.image();
    if (image.isNull()) {
        qWarning() << "Could not map a wl_shm client buffer";
        destroyTexture(texture);
        return;
    }

    uploadImage(texture, image, false);
    texture.originTopLeft = buffer.origin() == QWaylandSurface::OriginTopLeft;
}

void Gl13Renderer::drawSurface(SurfaceView *view, const QRect &rect)
{
    if (!m_gl || !view || rect.isEmpty())
        return;

    const auto it = m_textures.constFind(view);
    if (it == m_textures.cend() || !it->ready)
        return;

    Texture &texture = m_textures[view];
    texture.lastUsedFrame = m_frameIndex;
    drawTexturedQuad(texture, rect);
}

Gl13Renderer::Texture &Gl13Renderer::textureFor(const void *key)
{
    Texture &texture = m_textures[key];
    texture.lastUsedFrame = m_frameIndex;
    return texture;
}

void Gl13Renderer::uploadImage(Texture &texture, const QImage &source, bool smooth)
{
    QImage image = source;
    if (image.format() != QImage::Format_RGBA8888_Premultiplied)
        image = image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);

    setTexturingEnabled(true);

    const bool allocate = texture.id == 0;
    if (allocate) {
        m_gl->glGenTextures(1, &texture.id);
        m_gl->glBindTexture(GL_TEXTURE_2D, texture.id);
        const GLint filter = smooth ? GL_LINEAR : GL_NEAREST;
        m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    } else {
        m_gl->glBindTexture(GL_TEXTURE_2D, texture.id);
    }

    m_gl->glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    m_gl->glPixelStorei(GL_UNPACK_ROW_LENGTH, image.bytesPerLine() / 4);
    if (texture.size == image.size() && !allocate) {
        // Phase 4 turns this into a damage-driven partial upload.
        m_gl->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, image.width(), image.height(), GL_RGBA, GL_UNSIGNED_BYTE,
                              image.constBits());
    } else {
        m_gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, image.width(), image.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE,
                           image.constBits());
    }
    m_gl->glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);

    texture.size = image.size();
    texture.ready = true;
}

void Gl13Renderer::drawTexturedQuad(const Texture &texture, const QRect &rect)
{
    setTexturingEnabled(true);
    m_gl->glBindTexture(GL_TEXTURE_2D, texture.id);
    m_gl->glColor4f(1.0F, 1.0F, 1.0F, 1.0F);

    const GLfloat topV = texture.originTopLeft ? 0.0F : 1.0F;
    const GLfloat bottomV = 1.0F - topV;

    m_gl->glBegin(GL_QUADS);
    m_gl->glTexCoord2f(0.0F, topV);
    m_gl->glVertex2f(rect.left(), rect.top());
    m_gl->glTexCoord2f(1.0F, topV);
    m_gl->glVertex2f(rect.right() + 1, rect.top());
    m_gl->glTexCoord2f(1.0F, bottomV);
    m_gl->glVertex2f(rect.right() + 1, rect.bottom() + 1);
    m_gl->glTexCoord2f(0.0F, bottomV);
    m_gl->glVertex2f(rect.left(), rect.bottom() + 1);
    m_gl->glEnd();
}

void Gl13Renderer::setTexturingEnabled(bool enabled)
{
    if (m_texturingEnabled == enabled)
        return;

    m_texturingEnabled = enabled;
    if (enabled)
        m_gl->glEnable(GL_TEXTURE_2D);
    else
        m_gl->glDisable(GL_TEXTURE_2D);
}

void Gl13Renderer::destroyTexture(Texture &texture)
{
    if (texture.id != 0 && m_gl)
        m_gl->glDeleteTextures(1, &texture.id);

    const quint64 lastUsedFrame = texture.lastUsedFrame;
    texture = {};
    texture.lastUsedFrame = lastUsedFrame;
}

void Gl13Renderer::collectGarbage()
{
    for (auto it = m_textures.begin(); it != m_textures.end();) {
        if (it->lastUsedFrame + kTextureGracePeriod >= m_frameIndex) {
            ++it;
            continue;
        }
        destroyTexture(it.value());
        it = m_textures.erase(it);
    }
}

} // namespace bqs
