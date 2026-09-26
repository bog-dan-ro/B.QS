#include "shell/deskbar/TrayLayout.hpp"

#include <QWidget>
#include <algorithm>

namespace bqs::shell {

namespace {

QSize effectiveItemSize(const QLayoutItem *item)
{
    if (!item)
        return QSize(0, 0);

    QSize size = item->sizeHint();
    const QSize minSize = item->minimumSize();
    const QSize maxSize = item->maximumSize();

    if (size.width() <= 0)
        size.setWidth(minSize.width() > 0 ? minSize.width() : (item->widget() ? item->widget()->width() : 0));
    if (size.height() <= 0)
        size.setHeight(minSize.height() > 0 ? minSize.height() : (item->widget() ? item->widget()->height() : 0));

    if (minSize.isValid()) {
        if (minSize.width() > 0 && size.width() < minSize.width())
            size.setWidth(minSize.width());
        if (minSize.height() > 0 && size.height() < minSize.height())
            size.setHeight(minSize.height());
    }
    if (maxSize.isValid()) {
        if (maxSize.width() > 0 && size.width() > maxSize.width())
            size.setWidth(maxSize.width());
        if (maxSize.height() > 0 && size.height() > maxSize.height())
            size.setHeight(maxSize.height());
    }

    return QSize((std::max)(0, size.width()), (std::max)(0, size.height()));
}

} // namespace

TrayLayout::TrayLayout(QWidget *parent) : QLayout(parent)
{
}

TrayLayout::~TrayLayout()
{
    QLayoutItem *item = nullptr;
    while ((item = takeAt(0)) != nullptr)
        delete item;
}

void TrayLayout::addWidget(QWidget *widget, Anchor anchor, int index)
{
    if (!widget)
        return;

    auto it = std::find_if(m_items.begin(), m_items.end(),
                           [widget](const LayoutItem &item) { return item.item && item.item->widget() == widget; });
    if (it != m_items.end()) {
        it->anchor = anchor;
        it->index = (index == -1) ? m_globalIndex++ : index;
    } else {
        QLayout::addWidget(widget);
        it = std::find_if(m_items.begin(), m_items.end(),
                          [widget](const LayoutItem &item) { return item.item && item.item->widget() == widget; });
        if (it != m_items.end()) {
            it->anchor = anchor;
            it->index = (index == -1) ? m_globalIndex++ : index;
        }
    }
    sortItems();
    invalidate();
}

void TrayLayout::addItem(QLayoutItem *item)
{
    m_items.append({ .item = item, .anchor = Anchor::Flow, .index = m_globalIndex++ });
    invalidate();
}

QLayoutItem *TrayLayout::itemAt(int index) const
{
    if (index >= 0 && index < m_items.size())
        return m_items[index].item;
    return nullptr;
}

QLayoutItem *TrayLayout::takeAt(int index)
{
    if (index >= 0 && index < m_items.size()) {
        QLayoutItem *item = m_items.takeAt(index).item;
        invalidate();
        return item;
    }
    return nullptr;
}

int TrayLayout::count() const
{
    return m_items.size();
}

int TrayLayout::indexOf(const QWidget *widget) const
{
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items[i].item && m_items[i].item->widget() == widget)
            return i;
    }
    return -1;
}

int TrayLayout::indexOf(const QLayoutItem *item) const
{
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items[i].item == item)
            return i;
    }
    return -1;
}

void TrayLayout::sortItems()
{
    std::stable_sort(m_items.begin(), m_items.end(), [](const LayoutItem &l, const LayoutItem &r) {
        if (l.anchor != r.anchor)
            return l.anchor < r.anchor;
        return l.index < r.index;
    });
}

QSize TrayLayout::minimumSize() const
{
    int minW = 0;
    int minH = 0;
    int totalTopRightWidth = 0;
    const int hSpacing = spacing() >= 0 ? spacing() : 0;
    int topRightCount = 0;

    for (const auto &item : std::as_const(m_items)) {
        if (!item.item || (item.item->widget() && item.item->widget()->isHidden()))
            continue;
        const QSize s = effectiveItemSize(item.item);
        minW = (std::max)(minW, s.width());
        minH = (std::max)(minH, s.height());
        if (item.anchor == Anchor::TopRight) {
            totalTopRightWidth += s.width();
            topRightCount++;
        }
    }
    if (topRightCount > 1)
        totalTopRightWidth += (topRightCount - 1) * hSpacing;

    minW = (std::max)(minW, totalTopRightWidth);
    const QMargins m = contentsMargins();
    return QSize(minW + m.left() + m.right(), minH + m.top() + m.bottom());
}

QSize TrayLayout::sizeHint() const
{
    if (geometry().width() > 0)
        return QSize(geometry().width(), heightForWidth(geometry().width()));

    int totalW = 0;
    int maxH = 0;
    int visibleCount = 0;
    for (const auto &item : std::as_const(m_items)) {
        if (!item.item || (item.item->widget() && item.item->widget()->isHidden()))
            continue;
        const QSize s = effectiveItemSize(item.item);
        totalW += s.width();
        maxH = (std::max)(maxH, s.height());
        visibleCount++;
    }
    const QMargins m = contentsMargins();
    const int hSpacing = spacing() >= 0 ? spacing() : 0;
    if (visibleCount > 1)
        totalW += (visibleCount - 1) * hSpacing;
    return QSize(totalW + m.left() + m.right(), maxH + m.top() + m.bottom());
}

Qt::Orientations TrayLayout::expandingDirections() const
{
    return { };
}

void TrayLayout::setGeometry(const QRect &rect)
{
    QLayout::setGeometry(rect);
    doLayout(rect, false);
}

bool TrayLayout::hasHeightForWidth() const
{
    return true;
}

int TrayLayout::heightForWidth(int width) const
{
    return doLayout(QRect(0, 0, width, 0), true);
}

int TrayLayout::minimumHeightForWidth(int width) const
{
    return heightForWidth(width);
}

int TrayLayout::doLayout(const QRect &rect, bool testOnly) const
{
    const QMargins m = contentsMargins();
    const int left = rect.x() + m.left();
    const int top = rect.y() + m.top();
    const int availableWidth = (std::max)(0, rect.width() - (m.left() + m.right()));
    const int hSpacing = spacing() >= 0 ? spacing() : 0;
    const int vSpacing = spacing() >= 0 ? spacing() : 0;

    QList<const LayoutItem *> topLeft;
    QList<const LayoutItem *> topRight;
    QList<const LayoutItem *> flow;

    for (const auto &item : std::as_const(m_items)) {
        if (!item.item || (item.item->widget() && item.item->widget()->isHidden()))
            continue;
        if (item.anchor == Anchor::TopLeft)
            topLeft.append(&item);
        else if (item.anchor == Anchor::TopRight)
            topRight.append(&item);
        else
            flow.append(&item);
    }

    if (topLeft.isEmpty() && topRight.isEmpty() && flow.isEmpty())
        return m.top() + m.bottom();

    // 1. Calculate space required by TopRight items on Row 0
    int totalTopRightWidth = 0;
    for (int i = 0; i < topRight.size(); ++i) {
        int w = effectiveItemSize(topRight[i]->item).width();
        totalTopRightWidth += w;
        if (i > 0)
            totalTopRightWidth += hSpacing;
    }

    int remainingRow0Space = availableWidth - totalTopRightWidth;
    if (!topRight.isEmpty() && remainingRow0Space > 0)
        remainingRow0Space -= hSpacing;
    if (remainingRow0Space < 0)
        remainingRow0Space = 0;

    // 2. Fit TopLeft items onto Row 0
    QList<const LayoutItem *> row0LeftItems;
    int nextTopLeftIdx = 0;
    while (nextTopLeftIdx < topLeft.size()) {
        int w = effectiveItemSize(topLeft[nextTopLeftIdx]->item).width();
        int needed = row0LeftItems.isEmpty() ? w : (hSpacing + w);
        if (needed <= remainingRow0Space) {
            row0LeftItems.append(topLeft[nextTopLeftIdx]);
            remainingRow0Space -= needed;
            nextTopLeftIdx++;
        } else {
            break;
        }
    }

    // 3. Fit Flow items into the remaining space of Row 0
    int nextFlowIdx = 0;
    while (nextFlowIdx < flow.size()) {
        int w = effectiveItemSize(flow[nextFlowIdx]->item).width();
        int needed = row0LeftItems.isEmpty() ? w : (hSpacing + w);
        if (needed <= remainingRow0Space) {
            row0LeftItems.append(flow[nextFlowIdx]);
            remainingRow0Space -= needed;
            nextFlowIdx++;
        } else {
            break;
        }
    }

    // 4. Determine Row 0 height
    int row0Height = 0;
    for (const auto *it : row0LeftItems)
        row0Height = (std::max)(row0Height, effectiveItemSize(it->item).height());
    for (const auto *it : topRight)
        row0Height = (std::max)(row0Height, effectiveItemSize(it->item).height());

    // 5. Position Row 0 items if not testOnly
    if (!testOnly) {
        int curX = left;
        for (const auto *it : row0LeftItems) {
            const QSize s = effectiveItemSize(it->item);
            int itemW = s.width();
            int itemH = s.height();
            int itemY = top + (row0Height - itemH) / 2;
            it->item->setGeometry(QRect(curX, itemY, itemW, itemH));
            curX += itemW + hSpacing;
        }

        int rightX = (std::max)(left, rect.x() + rect.width() - m.right() - totalTopRightWidth);
        for (const auto *it : topRight) {
            const QSize s = effectiveItemSize(it->item);
            int itemW = s.width();
            int itemH = s.height();
            int itemY = top + (row0Height - itemH) / 2;
            it->item->setGeometry(QRect(rightX, itemY, itemW, itemH));
            rightX += itemW + hSpacing;
        }
    }

    int curY = top + row0Height;

    // 6. Gather remaining items for subsequent rows (Row 1, 2, ...)
    QList<const LayoutItem *> remainingItems;
    for (int i = nextTopLeftIdx; i < topLeft.size(); ++i)
        remainingItems.append(topLeft[i]);
    for (int i = nextFlowIdx; i < flow.size(); ++i)
        remainingItems.append(flow[i]);

    // 7. Lay out subsequent rows
    int itemIdx = 0;
    bool isFirstSubsequentRow = true;
    while (itemIdx < remainingItems.size()) {
        if (row0Height > 0 || !isFirstSubsequentRow)
            curY += vSpacing;
        isFirstSubsequentRow = false;

        QList<const LayoutItem *> rowItems;
        int curRowWidth = 0;

        while (itemIdx < remainingItems.size()) {
            int w = effectiveItemSize(remainingItems[itemIdx]->item).width();
            int needed = rowItems.isEmpty() ? w : (hSpacing + w);
            if (rowItems.isEmpty() || (curRowWidth + needed <= availableWidth)) {
                rowItems.append(remainingItems[itemIdx]);
                curRowWidth += needed;
                itemIdx++;
            } else {
                break;
            }
        }

        int rowHeight = 0;
        for (const auto *it : rowItems)
            rowHeight = (std::max)(rowHeight, effectiveItemSize(it->item).height());

        if (!testOnly) {
            int curX = left;
            for (const auto *it : rowItems) {
                const QSize s = effectiveItemSize(it->item);
                int itemW = s.width();
                int itemH = s.height();
                int itemY = curY + (rowHeight - itemH) / 2;
                it->item->setGeometry(QRect(curX, itemY, itemW, itemH));
                curX += itemW + hSpacing;
            }
        }

        curY += rowHeight;
    }

    return curY - rect.y() + m.bottom();
}

} // namespace bqs::shell
