#pragma once

#include "renderer/DrawPrimitives.hpp"

#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QMargins>
#include <QRect>
#include <QVarLengthArray>

namespace bqs::deco {

/*!
 * Parts of a decorated window that the window manager can hit-test.
 *
 * \c Client is the client surface itself; everything else is compositor-owned
 * decoration.
 */
enum class Region {
    None,
    Client,
    Tab,
    CloseButton,
    ZoomButton,
    BorderTop,
    BorderLeft,
    BorderRight,
    BorderBottom,
    CornerTopLeft,
    CornerTopRight,
    CornerBottomLeft,
    CornerBottomRight,
};

//! The resize edges implied by \a region, or no edges for non-resize regions.
Qt::Edges resizeEdges(Region region);

//! The cursor shape B.QS shows while the pointer is over \a region.
Qt::CursorShape cursorShape(Region region);

//! The cursor shape for an in-progress resize along \a edges.
Qt::CursorShape cursorShapeForEdges(Qt::Edges edges);

//! Solid rectangles are the only thing the frame needs besides the tab image.
using ColoredRect = bqs::ColoredRect;
using RectList = bqs::ColoredRectList;

/*!
 * BeOS-inspired window frame: geometry, hit-testing and painting.
 *
 * The decoration is drawn with exactly two kinds of primitive so that the
 * OpenGL 1.3 renderer stays trivial:
 *
 * \list
 * \li the title tab, painted once with QPainter into a small QImage and cached
 *     until the title, the focus state or the tab width changes;
 * \li the borders, a handful of solid rectangles that never need a texture and
 *     are therefore free to follow an interactive resize at frame rate.
 * \endlist
 *
 * The colours, tab layers and button geometry follow Haiku's DefaultDecorator
 * (yellow active tab, grey inactive tab and marked bottom-right resize corner).
 */
class Decoration
{
public:
    explicit Decoration(const QFont &titleFont);

    const QFont &titleFont() const;
    int borderWidth() const;
    int tabHeight() const;
    int cornerSize() const;

    //! Distance from the client rectangle to the frame rectangle.
    QMargins margins() const;

    QRect frameRect(const QRect &clientRect) const;
    QSize frameSizeFor(const QSize &clientSize) const;
    QSize clientSizeFor(const QSize &frameSize) const;

    int tabWidth(const QString &title, int frameWidth) const;
    QRect tabRect(const QRect &clientRect, const QString &title) const;
    QRect closeButtonRect(const QRect &tabRect) const;
    QRect zoomButtonRect(const QRect &tabRect) const;

    Region hitTest(const QRect &clientRect, const QString &title, const QPoint &position) const;

    QImage renderTab(const QSize &size, const QString &title, bool active, bool closePressed,
                     bool zoomPressed, qreal devicePixelRatio) const;
    RectList borderRects(const QRect &clientRect) const;

    static QColor baseColor();

private:
    QFont m_titleFont;
    // Measuring the title is on the frame path, and constructing a QFontMetrics
    // means a font engine lookup every time.
    QFontMetrics m_titleMetrics;
    int m_tabHeight = 25;
};

} // namespace bqs::deco
