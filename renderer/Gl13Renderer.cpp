#include "renderer/Gl13Renderer.hpp"
#include "renderer/PixelConversion.hpp"

#include "compositor/LinuxDmabuf.hpp"
#include "compositor/SurfaceView.hpp"
#include "platform/DmabufImport.hpp"

#include <cmath>
#include <QByteArray>
#include <QDebug>
#include <QImage>
#include <QOpenGLTexture>
#include <QWaylandBufferRef>
#include <QWaylandSurface>
#include <QtMath>

#include <cstdio>

namespace bqs {
namespace {

//! Textures untouched for this many frames are dropped.
constexpr quint64 kTextureGracePeriod = 2;

/*!
 * The GL version, read from the context itself.
 *
 * B.QS does not go through QOpenGLContext for this: the DRM/KMS backend makes
 * its own EGL context current, and Qt knows nothing about it. Every entry point
 * the renderer uses is OpenGL 1.1 core, so there is nothing to resolve either.
 */
QPair<int, int> glVersion()
{
    const auto *version = reinterpret_cast<const char *>(glGetString(GL_VERSION));
    if (!version)
        return { 0, 0 };

    int major = 0;
    int minor = 0;
    // "1.3 Mesa 26.2.3" and "4.6 (Compatibility Profile) Mesa 26.1.6" both parse.
    if (std::sscanf(version, "%d.%d", &major, &minor) != 2)
        return { 0, 0 };
    return { major, minor };
}

bool isOpenGLES()
{
    const auto *version = reinterpret_cast<const char *>(glGetString(GL_VERSION));
    return version && QByteArray(version).startsWith("OpenGL ES");
}

/*!
 * \note A core profile returns nothing here, which reads as "no extensions" and
 * sends the renderer down its most conservative path. B.QS asks for a
 * compatibility context, so that is a fallback rather than a case.
 */
bool hasExtension(const char *name)
{
    const auto *extensions = reinterpret_cast<const char *>(glGetString(GL_EXTENSIONS));
    if (!extensions)
        return false;

    // Substring matching would accept a prefix of a longer name.
    const QByteArray list = QByteArray(" ") + extensions + " ";
    return list.contains(QByteArray(" ") + name + " ");
}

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
    releaseResources();
}

void Gl13Renderer::releaseResources()
{
    if (!m_initialized)
        return;

    for (Texture &texture : m_textures)
        destroyTexture(texture);
    m_textures.clear();
    m_initialized = false;
}

bool Gl13Renderer::initialize()
{
    if (isOpenGLES()) {
        qCritical() << "B.QS requires desktop OpenGL 1.3 compatibility support";
        return false;
    }

    const QPair<int, int> version = glVersion();
    if (version < qMakePair(1, 3)) {
        qCritical() << "B.QS requires OpenGL 1.3; obtained" << version.first << version.second;
        return false;
    }
    m_initialized = true;

    m_caps.npotTextures = (hasExtension("GL_ARB_texture_non_power_of_two") || version >= qMakePair(2, 0))
            // The XVR-1200 has no arbitrary texture sizes, so the padded path
            // has to be testable on hardware that does.
            && !qEnvironmentVariableIsSet("BQS_FORCE_POT");
    m_clearWithQuad = !qEnvironmentVariableIsEmpty("BQS_NO_CLEAR");
    m_caps.textureRectangle =
        hasExtension("GL_ARB_texture_rectangle") || hasExtension("GL_NV_texture_rectangle");
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &m_caps.maxTextureSize);

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    m_texturingEnabled = false;

    qInfo().noquote() << "B.QS renderer:" << reinterpret_cast<const char *>(glGetString(GL_RENDERER));
    qInfo().noquote() << "B.QS OpenGL:" << reinterpret_cast<const char *>(glGetString(GL_VERSION));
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
                              const QRegion &repaint, const QRegion &backdrop, const QPoint &origin,
                              const QSize &pixelSize)
{
    if (!m_initialized)
        return;

    ++m_frameIndex;
    m_logicalSize = logicalSize;
    m_origin = origin;
    m_devicePixelRatio = devicePixelRatio;
    m_repaint = repaint & QRegion(QRect(origin, logicalSize));
    m_clip = QRect();

    const QSize framebufferSize = pixelSize.isEmpty() ? (QSizeF(logicalSize) * devicePixelRatio).toSize() : pixelSize;
    glViewport(0, 0, framebufferSize.width(), framebufferSize.height());

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(origin.x(), origin.x() + logicalSize.width(), origin.y() + logicalSize.height(), origin.y(), -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    /*
     * The desktop backdrop is cleared only where this frame may draw.
     *
     * BQS_NO_CLEAR paints those same rectangles as geometry instead. On
     * hardware whose clear is a tag plane covering the whole surface rather
     * than the scissor box, a partial clear can discard what the rest of the
     * buffer already held, which looks like the display alternating between a
     * good frame and a stripped one.
     */
    const QRegion exposed = m_repaint & backdrop;
    if (exposed.isEmpty()) {
        // The caller covers every repainted pixel itself.
    } else if (m_clearWithQuad) {
        ColoredRectList rects;
        for (const QRect &rect : exposed)
            rects.append({ rect, clearColor });
        drawSolidRects(rects);
    } else {
        glClearColor(clearColor.redF(), clearColor.greenF(), clearColor.blueF(), 1.0F);
        for (const QRect &rect : exposed) {
            setScissor(rect);
            glClear(GL_COLOR_BUFFER_BIT);
        }
    }
}

QImage Gl13Renderer::readPixels(const QSize &pixelSize)
{
    if (!m_initialized || pixelSize.isEmpty())
        return {};
    // RGBA bytes are byte ordered, so this is right on SPARC as well.
    QImage image(pixelSize, QImage::Format_RGBA8888);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_PACK_SKIP_ROWS, 0);
    glReadPixels(0, 0, image.width(), image.height(), GL_RGBA, GL_UNSIGNED_BYTE, image.bits());
    return image.flipped(Qt::Vertical);
}

void Gl13Renderer::endFrame()
{
    if (!m_initialized)
        return;

    if (m_scissorEnabled) {
        glDisable(GL_SCISSOR_TEST);
        m_scissorEnabled = false;
    }
    setTexturingEnabled(false);
    glBindTexture(GL_TEXTURE_2D, 0);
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
    if (!m_initialized || rect.isEmpty())
        return;

    const PassList scissors = passes(rect);
    if (scissors.isEmpty())
        return;

    setTexturingEnabled(false);
    glColor4f(color.redF(), color.greenF(), color.blueF(), color.alphaF());
    for (const QRect &scissor : scissors) {
        setScissor(scissor);
        glBegin(GL_QUADS);
        glVertex2f(rect.left(), rect.top());
        glVertex2f(rect.right() + 1, rect.top());
        glVertex2f(rect.right() + 1, rect.bottom() + 1);
        glVertex2f(rect.left(), rect.bottom() + 1);
        glEnd();
    }
}

void Gl13Renderer::drawImage(const void *key, const QImage &image, quint64 revision, const QRect &rect,
                             const QRegion &revisionDamage, const QRectF &source)
{
    if (!m_initialized || rect.isEmpty() || image.isNull())
        return;

    /*
     * The image is rendered at the output's pixel size, so at a whole device
     * pixel ratio it maps one texel to one pixel and is sampled NEAREST.
     * Linear filtering changes nothing there in principle, but in practice the
     * XVR-1200 then gives a sharp edge a value one level apart depending on
     * the scissor it is drawn under: a layer repainted in part left its two
     * scanout buffers different by one level along the Deskbar's row edges,
     * and every swap between them was a visible change (the gate's blink
     * detector).  Only a fractional ratio, where texels and pixels do not
     * line up, needs the filter.
     */
    const qreal wholeRatio = std::round(m_devicePixelRatio);
    const bool smooth = wholeRatio < 1.0 || !qFuzzyCompare(m_devicePixelRatio, wholeRatio);
    Texture &texture = textureFor(key);
    if (!texture.ready || texture.revision != revision || texture.smooth != smooth) {
        const bool follows = texture.ready && texture.smooth == smooth && texture.revision + 1 == revision;
        uploadImage(texture, image, smooth, follows ? revisionDamage : QRegion());
        texture.revision = revision;
    }

    if (texture.ready)
        drawTexturedQuad(texture, rect, source);
}

void Gl13Renderer::syncSurface(SurfaceView *view)
{
    if (!m_initialized || !view)
        return;

    Texture &texture = textureFor(view);
    view->advance();
    const quint64 revision = view->bufferRevision();
    const bool sameView = texture.viewId == view->id();
    // Only the pixels a 1:1 wp_viewport crop shows are needed; the rest wait
    // until the crop moves over them.
    const QRect source = view->unscaledSource();
    if (sameView && texture.ready && texture.revision == revision
        && (texture.stale.isEmpty() || (!source.isEmpty() && !texture.stale.intersects(source))))
        return;
    const bool consecutive = sameView && texture.ready && texture.revision + 1 == revision
            && texture.owned && !texture.image;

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
        texture.revision = revision;
        texture.viewId = view->id();
        return;
    }

    // A view can switch from an EGLImage to SHM, including when a new
    // subsurface reuses a destroyed view's texture-cache address.
    if (!texture.owned || texture.image)
        destroyTexture(texture);

    const QImage image = buffer.image();
    if (image.isNull()) {
        qWarning() << "Could not map a wl_shm client buffer";
        destroyTexture(texture);
        return;
    }

    const bool reallocate = needsAllocation(texture, image.size(), false);
    if (reallocate)
        allocate(texture, image.size(), false);
    const QRect content(QPoint(0, 0), texture.contentSize);
    if (reallocate) {
        texture.stale = content;
    } else if (consecutive) {
        texture.stale |= view->currentBufferDamage();
    } else if (!sameView || texture.revision != revision) {
        texture.stale = content;
    }
    const QRegion needed = texture.stale & (source.isEmpty() ? content : source & content);
    uploadRegion(texture, image, needed);
    texture.stale -= needed;
    texture.revision = revision;
    texture.viewId = view->id();
    texture.originTopLeft = buffer.origin() == QWaylandSurface::OriginTopLeft;
}

bool Gl13Renderer::importBuffer(Texture &texture, const QWaylandBufferRef &buffer)
{
    /*
     * Deliberately NOT QWaylandBufferRef::toOpenGLTexture(). That returns a
     * QOpenGLTexture, and QOpenGLTexture::create() needs a current
     * QOpenGLContext -- which B.QS does not have and does not want: the DRM/KMS
     * backend makes its EGL context current directly (see the note at the top
     * of this file). So every accelerated buffer failed with "Requires a valid
     * current OpenGL context", textureId() stayed 0, and the compositor showed
     * an empty window for a client that was rendering perfectly well.
     *
     * The importer binds an EGLImage to a texture NAME, so no Qt GL wrapper is
     * needed anywhere on this path.
     */
    struct ::wl_resource *resource = const_cast<QWaylandBufferRef &>(buffer).wl_buffer();
    const platform::DmabufDescription *description = LinuxDmabuf::descriptionFor(resource);
    if (!description) {
        qWarning() << "B.QS was handed an accelerated client buffer it did not create";
        return false;
    }

    // A client commits a new wl_buffer per frame, so the previous import is
    // this view's to release before the next one replaces it.
    if (texture.image) {
        platform::DmabufImporter::destroyImage(texture.image);
        texture.image = nullptr;
    }

    const bool adopted = !texture.owned || texture.id == 0;
    if (adopted) {
        if (texture.id != 0 && !texture.owned)
            texture.id = 0;
        glGenTextures(1, &texture.id);
        texture.owned = true;
    }

    /*
     * GL_TEXTURE_2D first, GL_TEXTURE_RECTANGLE if the driver will not have it.
     * Mesa gives every imported dma-buf the RECT target on a driver without
     * non-power-of-two textures (dri_screen.c chooses it from
     * caps.npot_textures), and binding such a resource to GL_TEXTURE_2D fails
     * in st_bind_egl_image with GL_INVALID_OPERATION. The XVR-1200 is such a
     * driver, which is why this worked on a desktop GPU and showed an empty
     * window there. Asking rather than assuming keeps both kinds working.
     */
    texture.target = GL_TEXTURE_2D;
    texture.image = platform::DmabufImporter::createTexture(*description, texture.id,
                                                            texture.target);
    if (!texture.image) {
        texture.target = GL_TEXTURE_RECTANGLE;
        texture.image = platform::DmabufImporter::createTexture(*description, texture.id,
                                                                texture.target);
    }
    if (!texture.image) {
        // DmabufImporter has already said which target and format it refused.
        texture.target = GL_TEXTURE_2D;
        return false;
    }
    texture.contentSize = buffer.size();
    texture.allocatedSize = buffer.size();
    // Follow linux-dmabuf's declared row order. Driver copy/snapshot storage
    // must preserve these sampling semantics without compositor workarounds.
    texture.originTopLeft = !description->yInverted();
    texture.ready = true;

    if (adopted) {
        // The filters are the importing client's business, not ours, but a
        // texture without a usable minification filter samples as black.
        setTexturingEnabled(true, texture.target);
        glBindTexture(texture.target, texture.id);
        glTexParameteri(texture.target, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(texture.target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(texture.target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(texture.target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }

    if (!m_caps.bufferImport) {
        m_caps.bufferImport = true;
        qInfo() << "B.QS imports accelerated client buffers; no copy is made";
    }
    return true;
}

bool Gl13Renderer::drawSurface(SurfaceView *view, const QRect &rect, const QRectF &source)
{
    if (!m_initialized || !view || rect.isEmpty())
        return false;

    const auto it = m_textures.find(view);
    if (it == m_textures.end() || !it->ready)
        return false;

    it->lastUsedFrame = m_frameIndex;
    const PassList allScissors = passes(rect);
    if (allScissors.isEmpty())
        return true;

    const bool opaque = view->isOpaque();
    if (opaque) {
        glDisable(GL_BLEND);
        drawTexturedQuad(*it, rect, source, allScissors);
        glEnable(GL_BLEND);
        return true;
    }

    if (!view->unscaledSource().isEmpty()) {
        const QRegion opaqueSurface = view->declaredOpaqueRegion();
        if (!opaqueSurface.isEmpty() && opaqueSurface.rectCount() <= 8) {
            const QRegion opaqueWorld = opaqueSurface.translated(rect.topLeft()) & QRegion(rect);
            if (!opaqueWorld.isEmpty()) {
                QRegion scissorRegion;
                for (const QRect &s : allScissors)
                    scissorRegion |= s;
                const QRegion opaquePart = scissorRegion & opaqueWorld;
                const QRegion blendPart = scissorRegion - opaqueWorld;
                if (!opaquePart.isEmpty() && opaquePart.rectCount() + blendPart.rectCount() <= 12) {
                    PassList opaqueScissors;
                    for (const QRect &s : opaquePart)
                        opaqueScissors.append(s);
                    glDisable(GL_BLEND);
                    drawTexturedQuad(*it, rect, source, opaqueScissors);
                    glEnable(GL_BLEND);
                    if (!blendPart.isEmpty()) {
                        PassList blendScissors;
                        for (const QRect &s : blendPart)
                            blendScissors.append(s);
                        drawTexturedQuad(*it, rect, source, blendScissors);
                    }
                    return true;
                }
            }
        }
    }

    drawTexturedQuad(*it, rect, source, allScissors);
    return true;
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
        glGenTextures(1, &texture.id);
    glBindTexture(GL_TEXTURE_2D, texture.id);

    const GLint filter = smooth ? GL_LINEAR : GL_NEAREST;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // Allocated without data: padding beyond the content is never sampled,
    // because every B.QS draw maps texels to pixels one to one.
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, allocation.width(), allocation.height(), 0, GL_RGBA,
                       GL_UNSIGNED_BYTE, nullptr);

    texture.allocatedSize = allocation;
    texture.contentSize = contentSize.boundedTo(allocation);
    texture.smooth = smooth;
    texture.ready = false;
}

void Gl13Renderer::uploadImage(Texture &texture, const QImage &source, bool smooth, const QRegion &damage)
{
    const bool reallocate = needsAllocation(texture, source.size(), smooth);
    if (reallocate)
        allocate(texture, source.size(), smooth);

    const QRect content(QPoint(0, 0), texture.contentSize);
    uploadRegion(texture, source, reallocate || damage.isEmpty() ? QRegion(content) : damage & content);
}

bool Gl13Renderer::needsAllocation(const Texture &texture, const QSize &contentSize, bool smooth) const
{
    return texture.id == 0 || texture.contentSize != contentSize
            || texture.allocatedSize != allocationSizeFor(contentSize) || texture.smooth != smooth;
}

void Gl13Renderer::uploadRegion(Texture &texture, const QImage &source, const QRegion &region)
{
    setTexturingEnabled(true);
    glBindTexture(GL_TEXTURE_2D, texture.id);

    /*
     * A buffer that is already in the renderer's own format is uploaded straight
     * out of the client's memory; anything else is converted one damage
     * rectangle at a time rather than whole.
     *
     * Clients send neither: wl_shm's XRGB8888 and ARGB8888 arrive as Qt's RGB32
     * and ARGB32, a host-order 0xAARRGGBB word, and Qt's converter shows up in a
     * profile at 7% of the frame. Handing that word to OpenGL as it lies -
     * GL_BGRA with GL_UNSIGNED_INT_8_8_8_8_REV, which is defined on the word
     * rather than on its bytes - looks like it should remove the conversion, and
     * it does remove Qt's. It was measured on the XVR-1200 and is **slower**:
     * 42-44% CPU against 36%, same frame count, because the texture's storage is
     * not that layout either and Mesa then unpacks it per pixel
     * (util_format_a8r8g8b8_unorm_unpack_rgba_8unorm). Qt's loop is the better
     * of the two conversions, so the conversion stays here.
     *
     * But it is done in one pass, not as copy() then convertToFormat(): those
     * read and write every texel twice, and allocate an image per rectangle.
     */
    const bool direct = source.format() == QImage::Format_RGBA8888_Premultiplied;
    const bool swizzle = canConvertToRgba8888(source.format());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    for (const QRect &rect : region) {
        if (direct) {
            glPixelStorei(GL_UNPACK_ROW_LENGTH, static_cast<GLint>(source.bytesPerLine() / 4));
            glPixelStorei(GL_UNPACK_SKIP_PIXELS, rect.x());
            glPixelStorei(GL_UNPACK_SKIP_ROWS, rect.y());
            glTexSubImage2D(GL_TEXTURE_2D, 0, rect.x(), rect.y(), rect.width(), rect.height(), GL_RGBA,
                                  GL_UNSIGNED_BYTE, source.constBits());
        } else if (swizzle) {
            const size_t texels = size_t(rect.width()) * size_t(rect.height());
            if (m_uploadScratch.size() < texels)
                m_uploadScratch.resize(texels);
            convertToRgba8888(source, rect, m_uploadScratch.data());
            glPixelStorei(GL_UNPACK_ROW_LENGTH, rect.width());
            glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
            glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
            glTexSubImage2D(GL_TEXTURE_2D, 0, rect.x(), rect.y(), rect.width(), rect.height(), GL_RGBA,
                                  GL_UNSIGNED_BYTE, m_uploadScratch.data());
        } else {
            const QImage tile = source.copy(rect).convertToFormat(QImage::Format_RGBA8888_Premultiplied);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, static_cast<GLint>(tile.bytesPerLine() / 4));
            glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
            glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
            glTexSubImage2D(GL_TEXTURE_2D, 0, rect.x(), rect.y(), rect.width(), rect.height(), GL_RGBA,
                                  GL_UNSIGNED_BYTE, tile.constBits());
        }
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);

    texture.ready = true;
}

void Gl13Renderer::drawSolidRects(const ColoredRectList &rects)
{
    if (!m_initialized || rects.isEmpty())
        return;

    QRect bounds;
    for (const ColoredRect &rect : rects)
        bounds |= rect.rect;

    const PassList scissors = passes(bounds);
    if (scissors.isEmpty())
        return;

    setTexturingEnabled(false);
    for (const QRect &scissor : scissors) {
        setScissor(scissor);
        glBegin(GL_QUADS);
        for (const ColoredRect &rect : rects) {
            if (rect.rect.isEmpty() || !rect.rect.intersects(scissor))
                continue;
            glColor4f(rect.color.redF(), rect.color.greenF(), rect.color.blueF(),
                      rect.color.alphaF());
            glVertex2f(rect.rect.left(), rect.rect.top());
            glVertex2f(rect.rect.right() + 1, rect.rect.top());
            glVertex2f(rect.rect.right() + 1, rect.rect.bottom() + 1);
            glVertex2f(rect.rect.left(), rect.rect.bottom() + 1);
        }
        glEnd();
    }
}

void Gl13Renderer::drawTexturedQuad(const Texture &texture, const QRect &rect, const QRectF &source)
{
    drawTexturedQuad(texture, rect, source, passes(rect));
}

void Gl13Renderer::drawTexturedQuad(const Texture &texture, const QRect &rect, const QRectF &source,
                                    const PassList &scissors)
{
    if (scissors.isEmpty() || texture.allocatedSize.isEmpty())
        return;

    setTexturingEnabled(true, texture.target);
    glBindTexture(texture.target, texture.id);
    glColor4f(1.0F, 1.0F, 1.0F, 1.0F);

    // Texture coordinates are relative to the allocated size, which is larger
    // than the content when the texture had to be padded to a power of two.
    // A rectangle texture is the exception: it is addressed in texels, so the
    // divisor is one and the content rectangle is already the coordinates.
    const QRectF content = source.isEmpty() ? QRectF(QPointF(0, 0), QSizeF(texture.contentSize))
                                            : source.intersected(QRectF(QPointF(0, 0),
                                                                        QSizeF(texture.contentSize)));
    const QSizeF divisor = texture.target == GL_TEXTURE_RECTANGLE
            ? QSizeF(1.0, 1.0)
            : QSizeF(texture.allocatedSize);
    const GLfloat left = GLfloat(content.left() / divisor.width());
    const GLfloat right = GLfloat(content.right() / divisor.width());
    const GLfloat near = GLfloat(content.top() / divisor.height());
    const GLfloat far = GLfloat(content.bottom() / divisor.height());
    const GLfloat topV = texture.originTopLeft ? near : far;
    const GLfloat bottomV = texture.originTopLeft ? far : near;

    /*
     * The XVR-1200 fills the whole quad and only then drops what the scissor
     * cuts off, so a tile repainted in five rectangles costs five tiles. Where
     * texels and pixels line up, draw each rectangle as a quad of its own size.
     */
    const qreal ratio = std::round(m_devicePixelRatio);
    if (ratio >= 1.0 && qFuzzyCompare(m_devicePixelRatio, ratio)
        && content.size() == QSizeF(rect.size()) * ratio
        && content.topLeft() == QPointF(content.topLeft().toPoint())) {
        QRect bounds;
        for (const QRect &scissor : scissors)
            bounds |= scissor & rect;
        if (bounds.isEmpty())
            return;
        setScissor(bounds);
        const auto texU = [&](int x) {
            return GLfloat((content.left() + (x - rect.left()) * ratio) / divisor.width());
        };
        const auto texV = [&](int y) {
            const qreal down = (y - rect.top()) * ratio;
            return GLfloat((texture.originTopLeft ? content.top() + down : content.bottom() - down)
                           / divisor.height());
        };
        glBegin(GL_QUADS);
        for (const QRect &scissor : scissors) {
            const QRect part = scissor & rect;
            if (part.isEmpty())
                continue;
            const int x2 = part.right() + 1;
            const int y2 = part.bottom() + 1;
            glTexCoord2f(texU(part.left()), texV(part.top()));
            glVertex2f(part.left(), part.top());
            glTexCoord2f(texU(x2), texV(part.top()));
            glVertex2f(x2, part.top());
            glTexCoord2f(texU(x2), texV(y2));
            glVertex2f(x2, y2);
            glTexCoord2f(texU(part.left()), texV(y2));
            glVertex2f(part.left(), y2);
        }
        glEnd();
        return;
    }

    for (const QRect &scissor : scissors) {
        setScissor(scissor);
        glBegin(GL_QUADS);
        glTexCoord2f(left, topV);
        glVertex2f(rect.left(), rect.top());
        glTexCoord2f(right, topV);
        glVertex2f(rect.right() + 1, rect.top());
        glTexCoord2f(right, bottomV);
        glVertex2f(rect.right() + 1, rect.bottom() + 1);
        glTexCoord2f(left, bottomV);
        glVertex2f(rect.left(), rect.bottom() + 1);
        glEnd();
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
        glEnable(GL_SCISSOR_TEST);
        m_scissorEnabled = true;
    }

    // Scissor coordinates are physical pixels measured from the bottom left. A
    // clip is rounded outwards: rounding it to the nearest pixel would shave a
    // column off the content and leave a seam at fractional scale factors.
    const qreal scale = m_devicePixelRatio;
    const QRect local = rect.translated(-m_origin);
    const int left = qFloor(local.x() * scale);
    const int right = qCeil((local.x() + local.width()) * scale);
    const int bottom = qFloor((m_logicalSize.height() - local.y() - local.height()) * scale);
    const int top = qCeil((m_logicalSize.height() - local.y()) * scale);
    glScissor(left, bottom, right - left, top - bottom);
}

void Gl13Renderer::setTexturingEnabled(bool enabled, GLenum target)
{
    if (m_texturingEnabled == enabled && (!enabled || m_texturingTarget == target))
        return;

    // Only one target may be enabled at a time, so a switch disables the other.
    if (m_texturingEnabled && (!enabled || m_texturingTarget != target))
        glDisable(m_texturingTarget);

    m_texturingEnabled = enabled;
    m_texturingTarget = target;
    if (enabled)
        glEnable(target);
}

void Gl13Renderer::destroyTexture(Texture &texture)
{
    if (texture.image) {
        platform::DmabufImporter::destroyImage(texture.image);
        texture.image = nullptr;
    }
    if (texture.owned && texture.id != 0 && m_initialized)
        glDeleteTextures(1, &texture.id);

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
