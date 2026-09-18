#include "renderer/Gl13Renderer.hpp"

#include "compositor/SurfaceView.hpp"

#include <QDebug>
#include <QImage>
#include <QOpenGLContext>
#include <QOpenGLFunctions_1_3>
#include <QOpenGLTexture>
#include <QOpenGLVersionFunctionsFactory>
#include <QWaylandBufferRef>
#include <QWaylandSurface>
#include <QtMath>

namespace bqs {
namespace {

//! Textures untouched for this many frames are dropped.
constexpr quint64 kTextureGracePeriod = 2;

int nextPowerOfTwo(int value)
{
    int result = 1;
    while (result < value)
        result <<= 1;
    return result;
}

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

    m_caps.npotTextures = (context->hasExtension(QByteArrayLiteral("GL_ARB_texture_non_power_of_two"))
                           || format.version() >= qMakePair(2, 0))
            // The XVR-1200 has no arbitrary texture sizes, so the padded path
            // has to be testable on hardware that does.
            && !qEnvironmentVariableIsSet("BQS_FORCE_POT");
    m_caps.textureRectangle = context->hasExtension(QByteArrayLiteral("GL_ARB_texture_rectangle"))
            || context->hasExtension(QByteArrayLiteral("GL_NV_texture_rectangle"));
    m_gl->glGetIntegerv(GL_MAX_TEXTURE_SIZE, &m_caps.maxTextureSize);

    m_gl->glDisable(GL_DEPTH_TEST);
    m_gl->glDisable(GL_CULL_FACE);
    m_gl->glDisable(GL_TEXTURE_2D);
    m_gl->glEnable(GL_BLEND);
    m_gl->glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    m_texturingEnabled = false;

    qInfo().noquote() << "B.QS renderer:" << reinterpret_cast<const char *>(m_gl->glGetString(GL_RENDERER));
    qInfo().noquote() << "B.QS OpenGL:" << reinterpret_cast<const char *>(m_gl->glGetString(GL_VERSION));
    qInfo().noquote() << "B.QS capabilities:" << m_caps.describe();
    return true;
}

const RendererCaps &Gl13Renderer::caps() const
{
    return m_caps;
}

void Gl13Renderer::noteBufferAge(int age)
{
    if (m_bufferAgeNoted)
        return;

    m_bufferAgeNoted = true;
    m_caps.bufferAge = age > 0;
    if (m_caps.bufferAge)
        qInfo() << "B.QS repaints damage only; the platform reports a buffer age of" << age;
    else
        qInfo() << "B.QS repaints the whole output; the platform reports no buffer age";
}

void Gl13Renderer::beginFrame(const QSize &logicalSize, qreal devicePixelRatio, const QColor &clearColor,
                              const QRegion &repaint)
{
    if (!m_gl)
        return;

    ++m_frameIndex;
    m_logicalSize = logicalSize;
    m_devicePixelRatio = devicePixelRatio;
    m_repaint = repaint & QRegion(QRect(QPoint(0, 0), logicalSize));
    m_clip = QRect();

    const QSize framebufferSize = (QSizeF(logicalSize) * devicePixelRatio).toSize();
    m_gl->glViewport(0, 0, framebufferSize.width(), framebufferSize.height());

    m_gl->glMatrixMode(GL_PROJECTION);
    m_gl->glLoadIdentity();
    m_gl->glOrtho(0.0, logicalSize.width(), logicalSize.height(), 0.0, -1.0, 1.0);
    m_gl->glMatrixMode(GL_MODELVIEW);
    m_gl->glLoadIdentity();

    // The desktop backdrop is cleared only where this frame may draw.
    m_gl->glClearColor(clearColor.redF(), clearColor.greenF(), clearColor.blueF(), 1.0F);
    for (const QRect &rect : m_repaint) {
        setScissor(rect);
        m_gl->glClear(GL_COLOR_BUFFER_BIT);
    }
}

void Gl13Renderer::endFrame()
{
    if (!m_gl)
        return;

    if (m_scissorEnabled) {
        m_gl->glDisable(GL_SCISSOR_TEST);
        m_scissorEnabled = false;
    }
    setTexturingEnabled(false);
    m_gl->glBindTexture(GL_TEXTURE_2D, 0);
    m_repaint = QRegion();
    collectGarbage();
}

void Gl13Renderer::setClip(const QRect &rect)
{
    m_clip = rect;
}

void Gl13Renderer::clearClip()
{
    m_clip = QRect();
}

void Gl13Renderer::drawSolidRect(const QRect &rect, const QColor &color)
{
    if (!m_gl || rect.isEmpty())
        return;

    const PassList scissors = passes(rect);
    if (scissors.isEmpty())
        return;

    setTexturingEnabled(false);
    m_gl->glColor4f(color.redF(), color.greenF(), color.blueF(), color.alphaF());
    for (const QRect &scissor : scissors) {
        setScissor(scissor);
        m_gl->glBegin(GL_QUADS);
        m_gl->glVertex2f(rect.left(), rect.top());
        m_gl->glVertex2f(rect.right() + 1, rect.top());
        m_gl->glVertex2f(rect.right() + 1, rect.bottom() + 1);
        m_gl->glVertex2f(rect.left(), rect.bottom() + 1);
        m_gl->glEnd();
    }
}

void Gl13Renderer::drawImage(const void *key, const QImage &image, quint64 revision, const QRect &rect)
{
    if (!m_gl || rect.isEmpty() || image.isNull())
        return;

    Texture &texture = textureFor(key);
    if (!texture.ready || texture.revision != revision) {
        uploadImage(texture, image, true, QRegion());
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
        // An accelerated client's buffer already lives in GPU memory: it is
        // imported as a texture rather than read back and uploaded.
        if (!importBuffer(texture, buffer))
            destroyTexture(texture);
        return;
    }

    if (!texture.owned) {
        // The client went from a GPU buffer back to shared memory.
        texture = {};
        texture.lastUsedFrame = m_frameIndex;
    }

    const QImage image = buffer.image();
    if (image.isNull()) {
        qWarning() << "Could not map a wl_shm client buffer";
        destroyTexture(texture);
        return;
    }

    // Surface damage is in surface coordinates; with a scaled buffer those are
    // not buffer pixels, so such a surface is re-uploaded whole.
    const bool scaled = view->surface() && view->surface()->bufferScale() != 1;
    uploadImage(texture, image, false, scaled ? QRegion() : view->currentDamage());
    texture.originTopLeft = buffer.origin() == QWaylandSurface::OriginTopLeft;
}

bool Gl13Renderer::importBuffer(Texture &texture, const QWaylandBufferRef &buffer)
{
    QOpenGLTexture *imported = const_cast<QWaylandBufferRef &>(buffer).toOpenGLTexture();
    if (!imported || imported->textureId() == 0) {
        qWarning() << "B.QS could not import an accelerated client buffer; the platform has no "
                      "client buffer integration";
        return false;
    }
    if (imported->target() != QOpenGLTexture::Target2D) {
        qWarning() << "B.QS can only sample a two-dimensional imported texture, not target"
                   << imported->target();
        return false;
    }

    if (texture.owned && texture.id != 0)
        m_gl->glDeleteTextures(1, &texture.id);

    const bool adopted = texture.id != imported->textureId();
    texture.id = imported->textureId();
    texture.owned = false;
    texture.contentSize = buffer.size();
    texture.allocatedSize = buffer.size();
    texture.originTopLeft = buffer.origin() == QWaylandSurface::OriginTopLeft;
    texture.ready = true;

    if (adopted) {
        // The filters are the importing client's business, not ours, but a
        // texture without a usable minification filter samples as black.
        setTexturingEnabled(true);
        m_gl->glBindTexture(GL_TEXTURE_2D, texture.id);
        m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }

    if (!m_caps.bufferImport) {
        m_caps.bufferImport = true;
        qInfo() << "B.QS imports accelerated client buffers; no copy is made";
    }
    return true;
}

void Gl13Renderer::drawSurface(SurfaceView *view, const QRect &rect, const QRectF &source)
{
    if (!m_gl || !view || rect.isEmpty())
        return;

    const auto it = m_textures.find(view);
    if (it == m_textures.end() || !it->ready)
        return;

    it->lastUsedFrame = m_frameIndex;
    drawTexturedQuad(*it, rect, source);
}

Gl13Renderer::Texture &Gl13Renderer::textureFor(const void *key)
{
    Texture &texture = m_textures[key];
    texture.lastUsedFrame = m_frameIndex;
    return texture;
}

QSize Gl13Renderer::allocationSizeFor(const QSize &contentSize) const
{
    QSize allocation = contentSize;
    if (!m_caps.npotTextures)
        allocation = QSize(nextPowerOfTwo(contentSize.width()), nextPowerOfTwo(contentSize.height()));

    if (m_caps.maxTextureSize > 0
        && (allocation.width() > m_caps.maxTextureSize || allocation.height() > m_caps.maxTextureSize)) {
        // Surfaces larger than one texture would need tiling, which B.QS does
        // not do yet; clamping at least keeps the frame drawable.
        qWarning() << "B.QS cannot hold a" << contentSize << "surface in one" << m_caps.maxTextureSize
                   << "texture";
        allocation = allocation.boundedTo(QSize(m_caps.maxTextureSize, m_caps.maxTextureSize));
    }
    return allocation;
}

void Gl13Renderer::allocate(Texture &texture, const QSize &contentSize, bool smooth)
{
    const QSize allocation = allocationSizeFor(contentSize);

    setTexturingEnabled(true);
    if (texture.id == 0)
        m_gl->glGenTextures(1, &texture.id);
    m_gl->glBindTexture(GL_TEXTURE_2D, texture.id);

    const GLint filter = smooth ? GL_LINEAR : GL_NEAREST;
    m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // Allocated without data: padding beyond the content is never sampled,
    // because every B.QS draw maps texels to pixels one to one.
    m_gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, allocation.width(), allocation.height(), 0, GL_RGBA,
                       GL_UNSIGNED_BYTE, nullptr);

    texture.allocatedSize = allocation;
    texture.contentSize = contentSize.boundedTo(allocation);
    texture.smooth = smooth;
    texture.ready = false;
}

void Gl13Renderer::uploadImage(Texture &texture, const QImage &source, bool smooth, const QRegion &damage)
{
    const bool reallocate = texture.id == 0 || texture.contentSize != source.size()
            || texture.allocatedSize != allocationSizeFor(source.size()) || texture.smooth != smooth;
    if (reallocate)
        allocate(texture, source.size(), smooth);
    else
        m_gl->glBindTexture(GL_TEXTURE_2D, texture.id);

    setTexturingEnabled(true);

    const QRect content(QPoint(0, 0), texture.contentSize);
    QRegion region = damage;
    if (reallocate || region.isEmpty())
        region = QRegion(content);
    else
        region &= QRegion(content);

    // A buffer that is already in the renderer's own format is uploaded
    // straight out of the client's memory; anything else is converted one
    // damage rectangle at a time rather than whole.
    const bool direct = source.format() == QImage::Format_RGBA8888_Premultiplied;
    m_gl->glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    for (const QRect &rect : region) {
        if (direct) {
            m_gl->glPixelStorei(GL_UNPACK_ROW_LENGTH, static_cast<GLint>(source.bytesPerLine() / 4));
            m_gl->glPixelStorei(GL_UNPACK_SKIP_PIXELS, rect.x());
            m_gl->glPixelStorei(GL_UNPACK_SKIP_ROWS, rect.y());
            m_gl->glTexSubImage2D(GL_TEXTURE_2D, 0, rect.x(), rect.y(), rect.width(), rect.height(), GL_RGBA,
                                  GL_UNSIGNED_BYTE, source.constBits());
        } else {
            const QImage tile = source.copy(rect).convertToFormat(QImage::Format_RGBA8888_Premultiplied);
            m_gl->glPixelStorei(GL_UNPACK_ROW_LENGTH, static_cast<GLint>(tile.bytesPerLine() / 4));
            m_gl->glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
            m_gl->glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
            m_gl->glTexSubImage2D(GL_TEXTURE_2D, 0, rect.x(), rect.y(), rect.width(), rect.height(), GL_RGBA,
                                  GL_UNSIGNED_BYTE, tile.constBits());
        }
    }
    m_gl->glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    m_gl->glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    m_gl->glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);

    texture.ready = true;
}

void Gl13Renderer::drawTexturedQuad(const Texture &texture, const QRect &rect, const QRectF &source)
{
    const PassList scissors = passes(rect);
    if (scissors.isEmpty() || texture.allocatedSize.isEmpty())
        return;

    setTexturingEnabled(true);
    m_gl->glBindTexture(GL_TEXTURE_2D, texture.id);
    m_gl->glColor4f(1.0F, 1.0F, 1.0F, 1.0F);

    // Texture coordinates are relative to the allocated size, which is larger
    // than the content when the texture had to be padded to a power of two.
    const QRectF content = source.isEmpty() ? QRectF(QPointF(0, 0), QSizeF(texture.contentSize))
                                            : source.intersected(QRectF(QPointF(0, 0),
                                                                        QSizeF(texture.contentSize)));
    const GLfloat left = GLfloat(content.left() / texture.allocatedSize.width());
    const GLfloat right = GLfloat(content.right() / texture.allocatedSize.width());
    const GLfloat near = GLfloat(content.top() / texture.allocatedSize.height());
    const GLfloat far = GLfloat(content.bottom() / texture.allocatedSize.height());
    const GLfloat topV = texture.originTopLeft ? near : far;
    const GLfloat bottomV = texture.originTopLeft ? far : near;

    for (const QRect &scissor : scissors) {
        setScissor(scissor);
        m_gl->glBegin(GL_QUADS);
        m_gl->glTexCoord2f(left, topV);
        m_gl->glVertex2f(rect.left(), rect.top());
        m_gl->glTexCoord2f(right, topV);
        m_gl->glVertex2f(rect.right() + 1, rect.top());
        m_gl->glTexCoord2f(right, bottomV);
        m_gl->glVertex2f(rect.right() + 1, rect.bottom() + 1);
        m_gl->glTexCoord2f(left, bottomV);
        m_gl->glVertex2f(rect.left(), rect.bottom() + 1);
        m_gl->glEnd();
    }
}

Gl13Renderer::PassList Gl13Renderer::passes(const QRect &target) const
{
    PassList result;
    const QRect effective = m_clip.isNull() ? target : target & m_clip;
    if (effective.isEmpty())
        return result;

    for (const QRect &rect : m_repaint) {
        const QRect scissor = rect & effective;
        if (!scissor.isEmpty())
            result.append(scissor);
    }
    return result;
}

void Gl13Renderer::setScissor(const QRect &rect)
{
    if (!m_scissorEnabled) {
        m_gl->glEnable(GL_SCISSOR_TEST);
        m_scissorEnabled = true;
    }

    // Scissor coordinates are physical pixels measured from the bottom left. A
    // clip is rounded outwards: rounding it to the nearest pixel would shave a
    // column off the content and leave a seam at fractional scale factors.
    const qreal scale = m_devicePixelRatio;
    const int left = qFloor(rect.x() * scale);
    const int right = qCeil((rect.x() + rect.width()) * scale);
    const int bottom = qFloor((m_logicalSize.height() - rect.y() - rect.height()) * scale);
    const int top = qCeil((m_logicalSize.height() - rect.y()) * scale);
    m_gl->glScissor(left, bottom, right - left, top - bottom);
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
    if (texture.owned && texture.id != 0 && m_gl)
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
