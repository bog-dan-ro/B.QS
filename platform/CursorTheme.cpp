#include "platform/CursorTheme.hpp"

#include <array>

namespace bqs::platform {
namespace {

/*!
 * The theme's own hotspots, scaled to the size we render at.
 *
 * Upstream states them against a 48-pixel reference and floors the division;
 * the artwork fills a little over half of its canvas, so B.QS renders that
 * canvas at 53 pixels and keeps the top left 32 of it (see the README beside
 * the images). The hotspots scale by the same 53/48, which puts each one in the
 * same place within the drawing as it is in the theme.
 */
struct ThemeEntry
{
    Qt::CursorShape shape;
    const char *name;
    int hotspotX;
    int hotspotY;
};

// Haiku's hand is the default cursor and the fallback for unknown shapes.
constexpr ThemeEntry kTheme[] = {
    { Qt::ArrowCursor, "Pointer", 2, 2 },
    { Qt::SizeHorCursor, "ResizeEastWest", 14, 12 },
    { Qt::SizeVerCursor, "ResizeNorthSouth", 13, 15 },
    { Qt::SizeFDiagCursor, "ResizeNorthWestSouthEast", 13, 13 },
    { Qt::SizeBDiagCursor, "ResizeNorthEastSouthWest", 12, 13 },
};

constexpr size_t kCount = std::size(kTheme);

} // namespace

const CursorSprite &cursorSprite(Qt::CursorShape shape)
{
    if (shape == Qt::BlankCursor) {
        static const CursorSprite blank;
        return blank;
    }

    // A fixed array rather than a hash: these references outlive the call, and
    // the theme is small enough that the lookup is not worth a container.
    static std::array<CursorSprite, kCount> sprites;

    size_t index = 0;
    for (size_t i = 0; i < kCount; ++i) {
        if (kTheme[i].shape == shape) {
            index = i;
            break;
        }
    }

    CursorSprite &sprite = sprites[index];
    if (sprite.image.isNull()) {
        sprite.image = QImage(
            QStringLiteral(":/bqs/cursors/%1.png").arg(QLatin1String(kTheme[index].name)));
        sprite.image.convertTo(QImage::Format_ARGB32);
        sprite.hotspot = QPoint(kTheme[index].hotspotX, kTheme[index].hotspotY);
    }
    return sprite;
}

} // namespace bqs::platform
