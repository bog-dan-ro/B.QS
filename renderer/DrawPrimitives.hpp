#pragma once

#include <QColor>
#include <QRect>
#include <QVarLengthArray>

namespace bqs {

//! A rectangle and the colour to fill it with.
struct ColoredRect
{
    QRect rect;
    QColor color;
};

/*!
 * A batch of solid rectangles, drawn in one go.
 *
 * The inline capacity holds a whole window frame - five colour rings, four
 * strips each - so building one costs no allocation.
 */
using ColoredRectList = QVarLengthArray<ColoredRect, 32>;

} // namespace bqs
