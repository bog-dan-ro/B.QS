#pragma once

#include <QImage>
#include <QRect>
#include <QtGlobal>

namespace bqs {

//! Whether convertToRgba8888() can read \a format.
constexpr bool canConvertToRgba8888(QImage::Format format)
{
    return format == QImage::Format_RGB32 || format == QImage::Format_ARGB32_Premultiplied;
}

/*!
 * The texel OpenGL's GL_RGBA/GL_UNSIGNED_BYTE wants for Qt's host-order
 * 0xAARRGGBB word: the bytes R, G, B, A in memory.  The same arithmetic as
 * Qt's own ARGB2RGBA, so the result is byte-identical to
 * QImage::convertToFormat(QImage::Format_RGBA8888_Premultiplied).
 */
constexpr quint32 argb32ToRgba8888(quint32 argb)
{
#if Q_BYTE_ORDER == Q_BIG_ENDIAN
    return (argb << 8) | (argb >> 24);
#else
    return (argb & 0xff00ff00u) | ((argb << 16) & 0x00ff0000u) | ((argb >> 16) & 0x000000ffu);
#endif
}

/*!
 * \a rect of \a source as tightly packed RGBA8888 texels in \a dst, which holds
 * rect.width() * rect.height() of them.
 *
 * This is QImage::copy() and convertToFormat() in ONE pass.  The two-step form
 * reads and writes the rectangle twice and allocates an image for it each
 * time.  On the Blade that was 13% of all samples while a terminal was being
 * resized, when every commit is a whole new buffer.
 *
 * \a source must satisfy canConvertToRgba8888().  Premultiplied ARGB needs no
 * arithmetic, only the byte order.  RGB32 (a wl_shm XRGB8888 buffer) is made
 * opaque: its top byte is undefined, and Qt would pass it through as alpha.
 */
inline void convertToRgba8888(const QImage &source, const QRect &rect, quint32 *dst)
{
    const quint32 opaque = source.format() == QImage::Format_RGB32 ? 0xff000000u : 0u;
    const int width = rect.width();

    for (int y = rect.top(); y <= rect.bottom(); ++y) {
        const quint32 *src = reinterpret_cast<const quint32 *>(source.constScanLine(y)) + rect.left();
        for (int x = 0; x < width; ++x)
            dst[x] = argb32ToRgba8888(src[x] | opaque);
        dst += width;
    }
}

} // namespace bqs
