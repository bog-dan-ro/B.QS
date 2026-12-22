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
inline void convertToRgba8888(const QImage &source, const QRect &rect, quint32 * __restrict__ dst)
{
    const quint32 opaque = source.format() == QImage::Format_RGB32 ? 0xff000000u : 0u;
    const int width = rect.width();
    const int height = rect.height();
    const qsizetype stride = source.bytesPerLine();
    const uchar * __restrict__ row = source.constBits() + qsizetype(rect.top()) * stride
            + qsizetype(rect.left()) * 4;

#if Q_BYTE_ORDER == Q_BIG_ENDIAN
    const quint64 opaque64 = opaque ? 0xff000000ff000000ULL : 0ULL;
    constexpr quint64 alphaMask = 0x000000ff000000ffULL;
#endif

    for (int y = 0; y < height; ++y) {
        const auto * __restrict__ src = reinterpret_cast<const quint32 *>(row);
        int x = 0;
#if Q_BYTE_ORDER == Q_BIG_ENDIAN
        if ((( quintptr(src) | quintptr(dst)) & 7u) == 0) {
            for (; x + 8 <= width; x += 8) {
#ifdef __sparc__
                __builtin_prefetch(src + x + 64, 0, 1);
#endif
                const auto * __restrict__ s64 = reinterpret_cast<const quint64 *>(src + x);
                auto * __restrict__ d64 = reinterpret_cast<quint64 *>(dst + x);
                const quint64 v0 = s64[0] | opaque64;
                const quint64 v1 = s64[1] | opaque64;
                const quint64 v2 = s64[2] | opaque64;
                const quint64 v3 = s64[3] | opaque64;
                d64[0] = ((v0 << 8) & ~alphaMask) | ((v0 >> 24) & alphaMask);
                d64[1] = ((v1 << 8) & ~alphaMask) | ((v1 >> 24) & alphaMask);
                d64[2] = ((v2 << 8) & ~alphaMask) | ((v2 >> 24) & alphaMask);
                d64[3] = ((v3 << 8) & ~alphaMask) | ((v3 >> 24) & alphaMask);
            }
            for (; x + 2 <= width; x += 2) {
                const quint64 v = *reinterpret_cast<const quint64 *>(src + x) | opaque64;
                *reinterpret_cast<quint64 *>(dst + x) =
                        ((v << 8) & ~alphaMask) | ((v >> 24) & alphaMask);
            }
        }
#endif
        for (; x < width; ++x)
            dst[x] = argb32ToRgba8888(src[x] | opaque);
        row += stride;
        dst += width;
    }
}

} // namespace bqs
