#include "shell/menu/PopupMenuView.hpp"

#include "decorations/BeLook.hpp"
#include "shell/menu/LauncherDelegates.hpp"

#include <QBoxLayout>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QListView>
#include <QMouseEvent>
#include <QPainter>
#include <QStandardItemModel>

namespace bqs::shell {
namespace {

constexpr int kFrameWidth = 2;
constexpr int kTextMargin = 14;
constexpr int kRightMargin = 20;
constexpr int kSeparatorHeight = 7;
constexpr int kLeadingSlotWidth = 22;

} // namespace

PopupMenuView::PopupMenuView(QWidget *parent) : QFrame(parent)
{
    setObjectName(QStringLiteral("popupFrame"));
    setMouseTracking(true);
    m_itemHeight = qMax(20, QFontMetrics(font()).height() + 6);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(kFrameWidth, kFrameWidth, kFrameWidth, kFrameWidth);
    layout->setSpacing(0);

    m_listView = new QListView(this);
    m_listView->setObjectName(QStringLiteral("popupList"));
    m_listView->setFrameShape(QFrame::NoFrame);
    m_listView->setMouseTracking(true);
    m_listView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_listView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_listView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_listView->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_listView->setStyleSheet(QStringLiteral("background-color: transparent; border: 0px;"));

    m_model = new QStandardItemModel(this);
    m_listView->setModel(m_model);
    m_listView->setItemDelegate(new PopupItemDelegate(m_listView));
    layout->addWidget(m_listView);

    connect(m_listView, &QListView::clicked, this, &PopupMenuView::onPopupItemClicked);
    connect(m_listView, &QListView::activated, this, &PopupMenuView::onPopupItemClicked);
    connect(m_listView, &QListView::entered, this, [this](const QModelIndex &index) {
        if (index.isValid() && !index.data(Qt::UserRole + 2).toBool()) {
            m_listView->setCurrentIndex(index);
            update();
            emit needsUpdate();
        }
    });
}

void PopupMenuView::setItems(const QList<MenuItem> &items)
{
    m_items = items;
    m_model->clear();
    for (int index = 0; index < m_items.size(); ++index) {
        const MenuItem &item = m_items.at(index);
        auto *modelItem = new QStandardItem(item.label);
        modelItem->setIcon(item.icon);
        modelItem->setData(item.id, Qt::UserRole);
        modelItem->setData(item.checked, Qt::UserRole + 1);
        modelItem->setData(item.separator, Qt::UserRole + 2);
        modelItem->setData(item.depth, Qt::UserRole + 3);
        modelItem->setEnabled(item.enabled && !item.separator);
        if (item.separator)
            modelItem->setSelectable(false);
        m_model->appendRow(modelItem);
    }
    m_listView->clearSelection();
    m_listView->setCurrentIndex(QModelIndex());
    update();
    emit needsUpdate();
}

QSize PopupMenuView::preferredSize() const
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

void PopupMenuView::clearHighlight()
{
    m_listView->clearSelection();
    m_listView->setCurrentIndex(QModelIndex());
    update();
    emit needsUpdate();
}

int PopupMenuView::nextSelectable(int from, int direction) const
{
    if (m_items.isEmpty())
        return -1;
    int index = from;
    for (int step = 0; step < m_items.size(); ++step) {
        index = (index + direction + m_items.size()) % m_items.size();
        if (!m_items.at(index).separator && m_items.at(index).enabled)
            return index;
    }
    return -1;
}

bool PopupMenuView::handleKey(QKeyEvent *event)
{
    switch (event->key()) {
    case Qt::Key_Up: {
        int row = m_listView->currentIndex().row();
        row = nextSelectable(row, -1);
        if (row >= 0) {
            m_listView->setCurrentIndex(m_model->index(row, 0));
            update();
            emit needsUpdate();
        }
        return true;
    }
    case Qt::Key_Down: {
        int row = m_listView->currentIndex().row();
        row = nextSelectable(row, 1);
        if (row >= 0) {
            m_listView->setCurrentIndex(m_model->index(row, 0));
            update();
            emit needsUpdate();
        }
        return true;
    }
    case Qt::Key_Escape:
        emit dismissed();
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space: {
        const QModelIndex current = m_listView->currentIndex();
        if (current.isValid())
            onPopupItemClicked(current);
        else
            emit dismissed();
        return true;
    }
    default:
        return false;
    }
}

void PopupMenuView::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    const QRect f = rect();
    painter.fillRect(f, look::panel());
    painter.fillRect(QRect(f.left(), f.top(), f.width(), 1), look::frameEdge());
    painter.fillRect(QRect(f.left(), f.top(), 1, f.height()), look::frameEdge());
    painter.fillRect(QRect(f.left(), f.bottom(), f.width(), 1), look::frameEdge());
    painter.fillRect(QRect(f.right(), f.top(), 1, f.height()), look::frameEdge());
    painter.fillRect(QRect(f.left() + 1, f.top() + 1, f.width() - 2, 1), look::menuInnerLight());
    painter.fillRect(QRect(f.left() + 1, f.top() + 1, 1, f.height() - 2), look::menuInnerLight());
    painter.fillRect(QRect(f.left() + 1, f.bottom() - 1, f.width() - 2, 1), look::menuInnerShadow());
    painter.fillRect(QRect(f.right() - 1, f.top() + 1, 1, f.height() - 2), look::menuInnerShadow());
}

void PopupMenuView::handleMouseMove(const QPoint &pos)
{
    const QPoint listPos = m_listView->mapFrom(this, pos);
    const QModelIndex index = m_listView->indexAt(listPos);
    if (index.isValid() && !index.data(Qt::UserRole + 2).toBool()) {
        if (m_listView->currentIndex() != index) {
            m_listView->setCurrentIndex(index);
            update();
            emit needsUpdate();
        }
    }
}

void PopupMenuView::handleMouseRelease(const QPoint &pos)
{
    const QPoint listPos = m_listView->mapFrom(this, pos);
    const QModelIndex index = m_listView->indexAt(listPos);
    if (index.isValid())
        onPopupItemClicked(index);
    else
        emit dismissed();
}

void PopupMenuView::mouseReleaseEvent(QMouseEvent *event)
{
    handleMouseRelease(event->position().toPoint());
}

void PopupMenuView::onPopupItemClicked(const QModelIndex &index)
{
    if (!index.isValid())
        return;
    const bool isSeparator = index.data(Qt::UserRole + 2).toBool();
    const bool isEnabled = (index.flags() & Qt::ItemIsEnabled) != 0;
    if (isSeparator || !isEnabled)
        return;
    const int id = index.data(Qt::UserRole).toInt();
    emit triggered(id);
}

} // namespace bqs::shell
