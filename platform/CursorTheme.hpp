#pragma once

#include <QImage>
#include <QPoint>
#include <Qt>

namespace bqs::platform {

/*!
 * One pointer image, ready for both the hardware sprite and QCursor.
 *
 * The image is at most as large as the Wildcat cursor plane takes (32x32), and
 * it is black and white: the hardware sprite has three colours - transparent,
 * foreground and background - and the driver picks between the two by luma, so
 * anything with real colour in it would come out as a silhouette.
 */
struct CursorSprite
{
    QImage image;
    QPoint hotspot;
};

//! The Haiku cursor for \a shape, or the pointer when the theme has no such shape.
const CursorSprite &cursorSprite(Qt::CursorShape shape);

} // namespace bqs::platform
