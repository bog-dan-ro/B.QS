#include "shell/MenuView.hpp"

#include "decorations/BeLook.hpp"

#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>

namespace bqs::shell {
namespace {

constexpr int kFrameWidth = 2;
constexpr int kTextMargin = 14;
constexpr int kRightMargin = 20;
constexpr int kSeparatorHeight = 7;
constexpr int kIconSize = 16;
constexpr int kLeadingSlotWidth = 22;

} // namespace

MenuView::MenuView(QWidget *parent) : ShellWidget(parent)
{
    setMouseTracking(true);
    m_itemHeight = qMax(20, QFontMetrics(font()).height() + 6);
}

void MenuView::setItems(const QList<MenuItem> &items)
{
    m_items = items;
    m_highlight = -1;
    invalidate();
}

QSize MenuView::preferredSize() const
{
    const QFontMetrics metrics(font());
    int width = 0;
    int height = 2 * kFrameWidth;
    bool hasLeadingItems = false;
    for (const MenuItem &item : m_items) {
        if (item.separator) {
            height += kSeparatorHeight;
            continue;
        }
        width = qMax(width, metrics.horizontalAdvance(item.label));
        hasLeadingItems |= item.checked || !item.icon.isNull();
        height += m_itemHeight;
    }
    return QSize(width + kTextMargin + (hasLeadingItems ? kLeadingSlotWidth : 0) + kRightMargin + 2 * kFrameWidth,
                 height);
}

void MenuView::clearHighlight()
{
    setHighlight(-1);
}

bool MenuView::handleKey(int key)
{
    switch (key) {
    case Qt::Key_Up:
        setHighlight(nextSelectable(m_highlight, -1));
        return true;
    case Qt::Key_Down:
        setHighlight(nextSelectable(m_highlight, 1));
        return true;
    case Qt::Key_Escape:
        emit dismissed();
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        if (m_highlight >= 0 && m_highlight < m_items.size())
            emit triggered(m_items.at(m_highlight).id);
        else
            emit dismissed();
        return true;
    default:
        return false;
    }
}

void MenuView::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    const QColor base = look::panel();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, false);

    // The reference menu is a two-pixel frame: a dark outline all round, then a
    // light line on the top and left and a shadowed one on the bottom and right.
    const QRect frame = rect();
    painter.fillRect(frame, base);
    painter.fillRect(QRect(frame.left(), frame.top(), frame.width(), 1), look::frameEdge());
    painter.fillRect(QRect(frame.left(), frame.top(), 1, frame.height()), look::frameEdge());
    painter.fillRect(QRect(frame.left(), frame.bottom(), frame.width(), 1), look::frameEdge());
    painter.fillRect(QRect(frame.right(), frame.top(), 1, frame.height()), look::frameEdge());
    painter.fillRect(QRect(frame.left() + 1, frame.top() + 1, frame.width() - 2, 1), look::menuInnerLight());
    painter.fillRect(QRect(frame.left() + 1, frame.top() + 1, 1, frame.height() - 2), look::menuInnerLight());
    painter.fillRect(QRect(frame.left() + 1, frame.bottom() - 1, frame.width() - 2, 1), look::menuInnerShadow());
    painter.fillRect(QRect(frame.right() - 1, frame.top() + 1, 1, frame.height() - 2), look::menuInnerShadow());

    bool hasLeadingItems = false;
    for (const MenuItem &item : std::as_const(m_items))
        hasLeadingItems |= item.checked || !item.icon.isNull();

    for (int index = 0; index < m_items.size(); ++index) {
        const MenuItem &item = m_items.at(index);
        const QRect itemArea = itemRect(index);
        if (item.separator) {
            const int y = itemArea.center().y();
            painter.fillRect(QRect(itemArea.left() + 4, y, itemArea.width() - 8, 1), look::menuInnerShadow());
            painter.fillRect(QRect(itemArea.left() + 4, y + 1, itemArea.width() - 8, 1), look::menuInnerLight());
            continue;
        }

        if (index == m_highlight) {
            look::paintVerticalGradient(&painter, itemArea.adjusted(0, 0, 0, -1), look::selectionTop(),
                                        look::selectionBottom());
            painter.fillRect(QRect(itemArea.left(), itemArea.bottom(), itemArea.width(), 1), look::selectionEdge());
        }

        painter.setPen(item.enabled ? look::text() : palette().color(QPalette::Disabled, QPalette::Text));
        const int indent = item.depth * 12;
        if (item.checked) {
            painter.drawText(itemArea.adjusted(4 + indent, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft,
                             QStringLiteral("✓"));
        } else if (!item.icon.isNull()) {
            const QRect iconArea(itemArea.left() + 4 + indent, itemArea.center().y() - kIconSize / 2, kIconSize,
                                 kIconSize);
            item.icon.paint(&painter, iconArea, Qt::AlignCenter, item.enabled ? QIcon::Normal : QIcon::Disabled);
        }
        const int leadingWidth = hasLeadingItems ? kLeadingSlotWidth : 0;
        painter.drawText(itemArea.adjusted(kTextMargin + leadingWidth + indent, 0, -kRightMargin, 0),
                         Qt::AlignVCenter | Qt::AlignLeft, item.label);
    }
}

void MenuView::mouseMoveEvent(QMouseEvent *event)
{
    setHighlight(itemAt(event->position().toPoint()));
}

void MenuView::mousePressEvent(QMouseEvent *event)
{
    setHighlight(itemAt(event->position().toPoint()));
}

void MenuView::mouseReleaseEvent(QMouseEvent *event)
{
    const int index = itemAt(event->position().toPoint());
    if (index < 0) {
        emit dismissed();
        return;
    }
    if (m_items.at(index).enabled)
        emit triggered(m_items.at(index).id);
}

void MenuView::leaveEvent(QEvent *event)
{
    Q_UNUSED(event);
    setHighlight(-1);
}

QRect MenuView::itemRect(int index) const
{
    int y = kFrameWidth;
    for (int i = 0; i < m_items.size(); ++i) {
        const int height = m_items.at(i).separator ? kSeparatorHeight : m_itemHeight;
        if (i == index)
            return QRect(kFrameWidth, y, width() - 2 * kFrameWidth, height);
        y += height;
    }
    return {};
}

int MenuView::itemAt(const QPoint &position) const
{
    for (int index = 0; index < m_items.size(); ++index) {
        if (m_items.at(index).separator || !m_items.at(index).enabled)
            continue;
        if (itemRect(index).contains(position))
            return index;
    }
    return -1;
}

void MenuView::setHighlight(int index)
{
    if (m_highlight == index)
        return;

    m_highlight = index;
    invalidate();
}

int MenuView::nextSelectable(int from, int direction) const
{
    if (m_items.isEmpty())
        return -1;

    int index = from;
    for (int step = 0; step < m_items.size(); ++step) {
        index += direction;
        if (index < 0)
            index = m_items.size() - 1;
        else if (index >= m_items.size())
            index = 0;
        if (!m_items.at(index).separator && m_items.at(index).enabled)
            return index;
    }
    return -1;
}

} // namespace bqs::shell
