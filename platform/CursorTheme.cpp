#include "platform/CursorTheme.hpp"

#include <array>

namespace bqs::platform {
namespace {

/*!
 * The theme's own hotspots, scaled to the size we render at.
 *
 * Upstream states them against a 48-pixel reference and floors the division, so
 * the numbers here are what xcursor-haiku's own 32-pixel output carries.
 */
struct ThemeEntry
{
    Qt::CursorShape shape;
    const char *name;
    int hotspotX;
    int hotspotY;
};

// The pointer comes first: it is what an unknown shape falls back to.
constexpr ThemeEntry kTheme[] = {
    { Qt::ArrowCursor, "Pointer", 1, 1 },
    { Qt::SizeHorCursor, "ResizeEastWest", 8, 7 },
    { Qt::SizeVerCursor, "ResizeNorthSouth", 8, 9 },
    { Qt::SizeFDiagCursor, "ResizeNorthWestSouthEast", 8, 8 },
    { Qt::SizeBDiagCursor, "ResizeNorthEastSouthWest", 7, 8 },
};

constexpr size_t kCount = std::size(kTheme);

} // namespace

const CursorSprite &cursorSprite(Qt::CursorShape shape)
{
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
