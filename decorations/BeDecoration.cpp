#include "decorations/BeDecoration.hpp"

#include <QFontMetrics>
#include <QPainter>

namespace bqs::deco {
namespace {

constexpr int kBorderWidth = 5;
constexpr int kCornerSize = 16;
constexpr int kTabMargin = 5;
constexpr int kTabGap = 5;
//! Slack so a title that just fits is not elided by a rounding hair.
constexpr int kTitleSlack = 2;

const QColor kPanel{ 216, 216, 216 };
const QColor kActiveTab{ 255, 203, 0 };
const QColor kInactiveTab{ 232, 232, 232 };
const QColor kActiveText{ 0, 0, 0 };
const QColor kInactiveText{ 80, 80, 80 };

/*!
 * BeOS tint_color(): a factor below 1.0 blends towards white, a factor above
 * 1.0 scales towards black, so 2.0 is black and 0.0 is white.
 */
QColor tint(const QColor &color, qreal factor)
{
    const auto shade = [factor](int channel) {
        const qreal value = factor < 1.0 ? 255.0 - (255.0 - channel) * factor : channel * (2.0 - factor);
        return qBound(0, qRound(value), 255);
    };
    return QColor(shade(color.red()), shade(color.green()), shade(color.blue()), color.alpha());
}

QColor lightOf(const QColor &color)
{
    return tint(color, 0.25);
}

QColor shadowOf(const QColor &color)
{
    return tint(color, 1.3);
}

QColor outlineOf(const QColor &color)
{
    return tint(color, 1.65);
}

void paintBevel(QPainter *painter, const QRect &rect, const QColor &fill, bool sunken)
{
    if (rect.isEmpty())
        return;

    painter->fillRect(rect, fill);

    const QColor topLeft = sunken ? shadowOf(fill) : lightOf(fill);
    const QColor bottomRight = sunken ? lightOf(fill) : shadowOf(fill);
    painter->fillRect(QRect(rect.left(), rect.top(), rect.width(), 1), topLeft);
    painter->fillRect(QRect(rect.left(), rect.top(), 1, rect.height()), topLeft);
    painter->fillRect(QRect(rect.left(), rect.bottom(), rect.width(), 1), bottomRight);
    painter->fillRect(QRect(rect.right(), rect.top(), 1, rect.height()), bottomRight);
}

int buttonSizeFor(int tabHeight)
{
    return qMax(8, tabHeight - 9);
}

} // namespace

Qt::Edges resizeEdges(Region region)
{
    switch (region) {
    case Region::BorderTop:
        return Qt::TopEdge;
    case Region::BorderLeft:
        return Qt::LeftEdge;
    case Region::BorderRight:
        return Qt::RightEdge;
    case Region::BorderBottom:
        return Qt::BottomEdge;
    case Region::CornerTopLeft:
        return Qt::TopEdge | Qt::LeftEdge;
    case Region::CornerTopRight:
        return Qt::TopEdge | Qt::RightEdge;
    case Region::CornerBottomLeft:
        return Qt::BottomEdge | Qt::LeftEdge;
    case Region::CornerBottomRight:
        return Qt::BottomEdge | Qt::RightEdge;
    default:
        return {};
    }
}

Qt::CursorShape cursorShape(Region region)
{
    switch (region) {
    case Region::BorderTop:
    case Region::BorderBottom:
        return Qt::SizeVerCursor;
    case Region::BorderLeft:
    case Region::BorderRight:
        return Qt::SizeHorCursor;
    case Region::CornerTopLeft:
    case Region::CornerBottomRight:
        return Qt::SizeFDiagCursor;
    case Region::CornerTopRight:
    case Region::CornerBottomLeft:
        return Qt::SizeBDiagCursor;
    default:
        return Qt::ArrowCursor;
    }
}

Qt::CursorShape cursorShapeForEdges(Qt::Edges edges)
{
    const bool left = edges & Qt::LeftEdge;
    const bool right = edges & Qt::RightEdge;
    const bool top = edges & Qt::TopEdge;
    const bool bottom = edges & Qt::BottomEdge;

    if ((top && left) || (bottom && right))
        return Qt::SizeFDiagCursor;
    if ((top && right) || (bottom && left))
        return Qt::SizeBDiagCursor;
    if (left || right)
        return Qt::SizeHorCursor;
    if (top || bottom)
        return Qt::SizeVerCursor;
    return Qt::ArrowCursor;
}

Decoration::Decoration(const QFont &titleFont) : m_titleFont(titleFont)
{
    m_tabHeight = qMax(20, QFontMetrics(m_titleFont).height() + 6);
}

const QFont &Decoration::titleFont() const
{
    return m_titleFont;
}

int Decoration::borderWidth() const
{
    return kBorderWidth;
}

int Decoration::tabHeight() const
{
    return m_tabHeight;
}

int Decoration::cornerSize() const
{
    return kCornerSize;
}

QMargins Decoration::margins() const
{
    return QMargins(kBorderWidth, kBorderWidth + m_tabHeight, kBorderWidth, kBorderWidth);
}

QRect Decoration::frameRect(const QRect &clientRect) const
{
    return clientRect.marginsAdded(margins());
}

QSize Decoration::frameSizeFor(const QSize &clientSize) const
{
    const QMargins frameMargins = margins();
    return QSize(clientSize.width() + frameMargins.left() + frameMargins.right(),
                 clientSize.height() + frameMargins.top() + frameMargins.bottom());
}

QSize Decoration::clientSizeFor(const QSize &frameSize) const
{
    const QMargins frameMargins = margins();
    return QSize(frameSize.width() - frameMargins.left() - frameMargins.right(),
                 frameSize.height() - frameMargins.top() - frameMargins.bottom());
}

int Decoration::tabWidth(const QString &title, int frameWidth) const
{
    const int buttons = 2 * buttonSizeFor(m_tabHeight);
    const int furniture = 2 * kTabMargin + buttons + 2 * kTabGap;
    const int natural = furniture + kTitleSlack + QFontMetrics(m_titleFont).horizontalAdvance(title);
    return qBound(1, qMax(natural, furniture), qMax(1, frameWidth));
}

QRect Decoration::tabRect(const QRect &clientRect, const QString &title) const
{
    const QRect frame = frameRect(clientRect);
    return QRect(frame.left(), frame.top(), tabWidth(title, frame.width()), m_tabHeight);
}

QRect Decoration::closeButtonRect(const QRect &tab) const
{
    const int size = buttonSizeFor(m_tabHeight);
    return QRect(tab.left() + kTabMargin, tab.top() + (tab.height() - size) / 2, size, size);
}

QRect Decoration::zoomButtonRect(const QRect &tab) const
{
    const int size = buttonSizeFor(m_tabHeight);
    return QRect(tab.right() - kTabMargin - size + 1, tab.top() + (tab.height() - size) / 2, size, size);
}

Region Decoration::hitTest(const QRect &clientRect, const QString &title, const QPoint &position) const
{
    if (clientRect.contains(position))
        return Region::Client;

    const QRect tab = tabRect(clientRect, title);
    if (tab.contains(position)) {
        if (closeButtonRect(tab).contains(position))
            return Region::CloseButton;
        if (zoomButtonRect(tab).contains(position))
            return Region::ZoomButton;
        return Region::Tab;
    }

    const QRect frame = frameRect(clientRect);
    const QRect body(QPoint(frame.left(), frame.top() + m_tabHeight), frame.bottomRight());
    if (!body.contains(position))
        return Region::None;

    const int corner = qMax(kBorderWidth, qMin(kCornerSize, qMin(body.width(), body.height()) / 2));
    const bool left = position.x() < body.left() + corner;
    const bool right = position.x() > body.right() - corner;
    const bool top = position.y() < body.top() + corner;
    const bool bottom = position.y() > body.bottom() - corner;

    if (top && left)
        return Region::CornerTopLeft;
    if (top && right)
        return Region::CornerTopRight;
    if (bottom && left)
        return Region::CornerBottomLeft;
    if (bottom && right)
        return Region::CornerBottomRight;
    if (position.y() < clientRect.top())
        return Region::BorderTop;
    if (position.y() > clientRect.bottom())
        return Region::BorderBottom;
    if (position.x() < clientRect.left())
        return Region::BorderLeft;
    return Region::BorderRight;
}

QImage Decoration::renderTab(const QSize &size, const QString &title, bool active, bool closePressed,
                             bool zoomPressed, qreal devicePixelRatio) const
{
    if (size.isEmpty())
        return {};

    QImage image((QSizeF(size) * devicePixelRatio).toSize(), QImage::Format_RGBA8888_Premultiplied);
    image.setDevicePixelRatio(devicePixelRatio);
    image.fill(Qt::transparent);

    const QColor tabColor = active ? kActiveTab : kInactiveTab;
    const QColor outline = outlineOf(tabColor);
    const QRect rect(QPoint(0, 0), size);

    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.fillRect(rect, tabColor);

    painter.fillRect(QRect(rect.left(), rect.top(), rect.width(), 1), outline);
    painter.fillRect(QRect(rect.left(), rect.top(), 1, rect.height()), outline);
    painter.fillRect(QRect(rect.right(), rect.top(), 1, rect.height()), outline);
    // No bottom outline: the border's own top line already separates the tab
    // from the frame, and two adjacent dark rows read as a gap.

    painter.fillRect(QRect(rect.left() + 1, rect.top() + 1, rect.width() - 2, 1), lightOf(tabColor));
    painter.fillRect(QRect(rect.left() + 1, rect.top() + 1, 1, rect.height() - 2), lightOf(tabColor));
    painter.fillRect(QRect(rect.right() - 1, rect.top() + 1, 1, rect.height() - 2), shadowOf(tabColor));

    const QRect close = closeButtonRect(rect);
    const QRect zoom = zoomButtonRect(rect);

    paintBevel(&painter, close, tabColor, closePressed);

    // The BeOS zoom widget is two overlapping squares: a large one towards the
    // bottom right and a small one in the top left corner.
    paintBevel(&painter, zoom.adjusted(3, 3, 0, 0), tabColor, zoomPressed);
    paintBevel(&painter, zoom.adjusted(0, 0, -5, -5), tabColor, zoomPressed);

    const int textLeft = close.right() + 1 + kTabGap;
    const int textRight = zoom.left() - 1 - kTabGap;
    if (textRight > textLeft && !title.isEmpty()) {
        const QRect textRect(textLeft, rect.top() + 1, textRight - textLeft + 1, rect.height() - 2);
        const QFontMetrics metrics(m_titleFont);
        painter.setFont(m_titleFont);
        painter.setPen(active ? kActiveText : kInactiveText);
        painter.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft,
                         metrics.elidedText(title, Qt::ElideRight, textRect.width()));
    }

    return image;
}

RectList Decoration::borderRects(const QRect &clientRect) const
{
    RectList rects;
    if (clientRect.isEmpty())
        return rects;

    const QRect frame = frameRect(clientRect);
    const QRect body(QPoint(frame.left(), frame.top() + m_tabHeight), frame.bottomRight());
    const int left = body.left();
    const int right = body.right();
    const int top = body.top();
    const int bottom = body.bottom();

    const QColor base = kPanel;
    const QColor outline = outlineOf(base);
    const QColor light = lightOf(base);
    const QColor shadow = shadowOf(base);

    // Flat border fill: four strips around the client area.
    rects.append({ QRect(left, top, body.width(), kBorderWidth), base });
    rects.append({ QRect(left, clientRect.top(), kBorderWidth, clientRect.height()), base });
    rects.append({ QRect(clientRect.right() + 1, clientRect.top(), kBorderWidth, clientRect.height()), base });
    rects.append({ QRect(left, clientRect.bottom() + 1, body.width(), kBorderWidth), base });

    // Dark outline. Its top run also separates the tab from the border.
    rects.append({ QRect(left, top, body.width(), 1), outline });
    rects.append({ QRect(left, top, 1, body.height()), outline });
    rects.append({ QRect(right, top, 1, body.height()), outline });
    rects.append({ QRect(left, bottom, body.width(), 1), outline });

    // Raised outer bevel.
    rects.append({ QRect(left + 1, top + 1, body.width() - 2, 1), light });
    rects.append({ QRect(left + 1, top + 1, 1, body.height() - 2), light });
    rects.append({ QRect(left + 1, bottom - 1, body.width() - 2, 1), shadow });
    rects.append({ QRect(right - 1, top + 1, 1, body.height() - 2), shadow });

    // Sunken bevel around the client area.
    rects.append({ QRect(clientRect.left() - 1, clientRect.top() - 1, clientRect.width() + 2, 1), shadow });
    rects.append({ QRect(clientRect.left() - 1, clientRect.top() - 1, 1, clientRect.height() + 2), shadow });
    rects.append({ QRect(clientRect.right() + 1, clientRect.top() - 1, 1, clientRect.height() + 2), light });
    rects.append({ QRect(clientRect.left() - 1, clientRect.bottom() + 1, clientRect.width() + 2, 1), light });

    // BeOS marks the resize corner with two lines rather than a grip pattern.
    const int corner = qMax(kBorderWidth, qMin(kCornerSize, qMin(body.width(), body.height()) / 2));
    rects.append({ QRect(right - corner, bottom - kBorderWidth + 1, 1, kBorderWidth), outline });
    rects.append({ QRect(right - kBorderWidth + 1, bottom - corner, kBorderWidth, 1), outline });

    return rects;
}

QColor Decoration::baseColor()
{
    return kPanel;
}

} // namespace bqs::deco
