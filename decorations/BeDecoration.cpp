#include "decorations/BeDecoration.hpp"

#include "decorations/BeLook.hpp"

#include <QFontMetrics>
#include <QPainter>

namespace bqs::deco {
namespace {

constexpr int kBorderWidth = 5;
constexpr int kCornerSize = 16;
constexpr int kTabMargin = 5;
constexpr int kTabGap = 10;
//! Haiku reserves another text offset between the natural title and zoom area.
constexpr int kTabTrailingSpace = 16;
//! Slack so a title that just fits is not elided by a rounding hair.
constexpr int kTitleSlack = 2;

int buttonSizeFor(int tabHeight)
{
    return qMax(8, tabHeight - 9);
}

void paintDecoratorButton(QPainter *painter, const QRect &rect, const QColor &base, bool down)
{
    if (rect.isEmpty())
        return;

    const QColor start = down ? look::tint(base, 1.15) : QColor(Qt::white);
    const QColor end = down ? look::tint(base, look::tabBevelTint()) : base;
    QLinearGradient gradient(rect.topLeft(), rect.bottomRight());
    gradient.setColorAt(0.0, start);
    gradient.setColorAt(1.0, end);
    painter->fillRect(rect.adjusted(1, 1, -1, -1), gradient);

    painter->setPen(look::shadow(base));
    painter->drawRect(rect.adjusted(0, 0, -1, -1));
}

void paintZoomButton(QPainter *painter, const QRect &rect, const QColor &base, bool down)
{
    const int largeInset = rect.width() / 4;
    paintDecoratorButton(painter, rect.adjusted(largeInset, largeInset, 0, 0), base, down);

    const int smallInset = qFloor(rect.width() / 2.1);
    paintDecoratorButton(painter, rect.adjusted(0, 0, -smallInset, -smallInset), base, down);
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

Decoration::Decoration(const QFont &titleFont) : m_titleFont(titleFont), m_titleMetrics(titleFont)
{
    m_titleFont.setBold(true);
    m_titleMetrics = QFontMetrics(m_titleFont);
    m_tabHeight = qMax(25, m_titleMetrics.height() + 7);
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
    const int furniture = 2 * kTabMargin + buttons + 2 * kTabGap + kTabTrailingSpace;
    const int natural = furniture + kTitleSlack + m_titleMetrics.horizontalAdvance(title);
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
    return QRect(tab.left() + kTabMargin, tab.top() + kTabMargin, size, size);
}

QRect Decoration::zoomButtonRect(const QRect &tab) const
{
    const int size = buttonSizeFor(m_tabHeight);
    return QRect(tab.right() - kTabMargin - size + 1, tab.top() + kTabMargin, size, size);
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

    const QColor tabColor = active ? look::activeTab() : look::inactiveTab();
    const QColor tabGradient = look::tint(tabColor, look::tabGradientTint());
    const QColor tabBevel = look::tint(tabColor, look::tabBevelTint());
    const QColor tabShadow = look::tint(tabColor, 1.075);
    const QColor frameLight = active ? QColor(157, 157, 157) : look::frameLine();
    const QColor frameDark = active ? QColor(132, 132, 132) : look::frameEdge();
    const QRect rect(QPoint(0, 0), size);

    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, false);

    // Haiku's tab is not just a gradient in an outline: it has an outer frame,
    // a one-pixel inner bevel, and only then the fill gradient.
    look::paintVerticalGradient(&painter, rect.adjusted(2, 2, -2, 0), tabGradient, tabColor);
    painter.fillRect(QRect(rect.left(), rect.top(), rect.width(), 1), frameLight);
    painter.fillRect(QRect(rect.left(), rect.top(), 1, rect.height()), frameLight);
    painter.fillRect(QRect(rect.right(), rect.top(), 1, rect.height()), frameDark);
    painter.fillRect(QRect(rect.left() + 1, rect.top() + 1, rect.width() - 2, 1), tabBevel);
    painter.fillRect(QRect(rect.left() + 1, rect.top() + 1, 1, rect.height() - 1), tabBevel);
    painter.fillRect(QRect(rect.right() - 1, rect.top() + 2, 1, rect.height() - 2), tabShadow);

    const QRect close = closeButtonRect(rect);
    const QRect zoom = zoomButtonRect(rect);

    paintDecoratorButton(&painter, close, tabColor, closePressed);
    paintZoomButton(&painter, zoom, tabColor, zoomPressed);

    const int textLeft = close.right() + 1 + kTabGap;
    const int textRight = zoom.left() - 1 - kTabGap;
    if (textRight > textLeft && !title.isEmpty()) {
        const QRect textRect(textLeft, rect.top() + 1, textRight - textLeft + 1, rect.height() - 2);
        const QFontMetrics metrics(m_titleFont);
        painter.setFont(m_titleFont);
        painter.setPen(active ? look::text() : look::dimmedText());
        painter.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft,
                         metrics.elidedText(title, Qt::ElideMiddle, textRect.width()));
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

    /*
     * A border is five one-pixel rings. In the reference every border strip is
     * shaded identically in screen space, as if lit from the top left: read left
     * to right, or top to bottom, the colours are always frame line, bright, mid,
     * dim, and then the far end - the frame line again where the strip meets the
     * client, the darker outer edge where it meets the desktop.
     */
    const QColor towardsClient[kBorderWidth] = { look::frameLine(), look::panelBright(), look::panelMid(),
                                                 look::panelDim(), look::frameLine() };
    const QColor towardsDesktop[kBorderWidth] = { look::frameLine(), look::panelBright(), look::panelMid(),
                                                  look::panelDim(), look::frameEdge() };

    for (int ring = 0; ring < kBorderWidth; ++ring) {
        rects.append({ QRect(body.left(), body.top() + ring, body.width(), 1), towardsClient[ring] });
        rects.append({ QRect(body.left(), clientRect.bottom() + 1 + ring, body.width(), 1),
                       towardsDesktop[ring] });
        rects.append({ QRect(body.left() + ring, clientRect.top(), 1, clientRect.height()),
                       towardsClient[ring] });
        rects.append({ QRect(clientRect.right() + 1 + ring, clientRect.top(), 1, clientRect.height()),
                       towardsDesktop[ring] });
    }

    // BeOS marks the resize corner with two lines rather than a grip pattern.
    const int corner = qMax(kBorderWidth, qMin(kCornerSize, qMin(body.width(), body.height()) / 2));
    rects.append({ QRect(body.right() - corner, body.bottom() - kBorderWidth + 1, 1, kBorderWidth),
                   look::frameLine() });
    rects.append({ QRect(body.right() - kBorderWidth + 1, body.bottom() - corner, kBorderWidth, 1),
                   look::frameLine() });

    return rects;
}

QColor Decoration::baseColor()
{
    return look::panel();
}

} // namespace bqs::deco
