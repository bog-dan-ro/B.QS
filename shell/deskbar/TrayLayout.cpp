#include "TrayLayout.hpp"

namespace bqs::shell {

TrayLayout::TrayLayout(QWidget *parent) : QLayout(parent) { }

TrayLayout::~TrayLayout()
{
    for (const auto &item : std::as_const(m_items))
        delete item.item;
}

void TrayLayout::addWidget(QWidget *widget, Anchor anchor, int index)
{
    static int globalIndex = 1000;
    QLayout::addWidget(widget);
    if (anchor == Anchor::Flow)
        return;
    auto item = std::find_if(m_items.begin(), m_items.end(),
                             [&](const LayoutItem &item) { return item.item->widget() == widget; });
    Q_ASSERT(item != m_items.end());
    if (item == m_items.end())
        return;
    item->anchor = anchor;
    item->index = index == -1 ? globalIndex++ : index;
    sortItems();
    // doLayout(geometry(), false);
}

QSize TrayLayout::sizeHint() const
{
    return minimumSize();
}

QSize TrayLayout::minimumSize() const
{
    QSize size;
    for (const auto &item : std::as_const(m_items)) {
        if (item.anchor != Anchor::Flow)
            size.rwidth() += item.item->minimumSize().width();
        else
            size = size.expandedTo(item.item->minimumSize());
    }

    const QMargins margins = contentsMargins();
    size += QSize(margins.left() + margins.right(), margins.top() + margins.bottom());
    return size;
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

void TrayLayout::addItem(QLayoutItem *item)
{
    m_items.push_back({ .item = item });
}

QLayoutItem *TrayLayout::itemAt(int index) const
{
    if (index > -1 && index < m_items.size())
        return m_items[index].item;
    return nullptr;
}

QLayoutItem *TrayLayout::takeAt(int index)
{
    if (index > -1 && index < m_items.size())
        return m_items.takeAt(index).item;
    return nullptr;
}

int TrayLayout::count() const
{
    return m_items.size();
}

void TrayLayout::sortItems()
{
    std::ranges::sort(m_items, [](const auto &l, const auto &r) {
        if (l.anchor != r.anchor)
            return l.anchor < r.anchor;
        return l.index < r.index;
    });
}

int TrayLayout::doLayout(const QRect &rect, bool testOnly) const
{
    return -1;
}

} // namespace bqs::shell
