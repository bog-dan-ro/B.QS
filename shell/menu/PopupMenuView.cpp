#include "shell/menu/PopupMenuView.hpp"

#include "decorations/BeLook.hpp"
#include "shell/menu/LauncherDelegates.hpp"

#include <QBoxLayout>
#include <QCoreApplication>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QListView>
#include <QMouseEvent>
#include <QPainter>
#include <QStandardItemModel>

namespace bqs::shell {

PopupMenuView::PopupMenuView(QWidget *parent) : QFrame(parent)
{
    setObjectName(QStringLiteral("popupFrame"));
    setMouseTracking(true);

    QFont popupFont = font();
    if (popupFont.pointSize() < 11)
        popupFont.setPointSize(11);
    setFont(popupFont);

    auto *layout = new QVBoxLayout(this);
    layout->setSizeConstraint(QLayout::SetNoConstraint);
    layout->setContentsMargins(kPopupFrameWidth, kPopupFrameWidth, kPopupFrameWidth, kPopupFrameWidth);
    layout->setSpacing(0);

    m_listView = new QListView(this);
    m_listView->setObjectName(QStringLiteral("popupList"));
    m_listView->setFrameShape(QFrame::NoFrame);
    m_listView->setMouseTracking(true);
    m_listView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_listView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_listView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_listView->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_listView->setSpacing(0);
    m_listView->setContentsMargins(0, 0, 0, 0);
    if (m_listView->viewport())
        m_listView->viewport()->setContentsMargins(0, 0, 0, 0);
    m_listView->setStyleSheet(
        QStringLiteral("QListView { background-color: transparent; border: 0px; padding: 0px; margin: 0px; }"));

    m_model = new QStandardItemModel(this);
    m_listView->setModel(m_model);
    m_listView->setItemDelegate(new PopupItemDelegate(m_listView));
    layout->addWidget(m_listView);

    connect(m_listView, &QListView::clicked, this, &PopupMenuView::onPopupItemClicked);
    connect(m_listView, &QListView::activated, this, &PopupMenuView::onPopupItemClicked);
    connect(m_listView, &QListView::entered, this, [this](const QModelIndex &index) {
        // Scrolling to a keyboard selection can put a new row under a still
        // pointer. That hover must not replace the keyboard's selection.
        if (!m_keyboardNavigation && index.isValid() && !index.data(Qt::UserRole + 2).toBool()) {
            m_listView->setCurrentIndex(index);
            update();
            emit needsUpdate();
        }
    });
}

void PopupMenuView::setItems(const QList<MenuItem> &items)
{
    m_keyboardNavigation = false;
    m_items = items;
    m_model->clear();
    bool hasLeading = false;
    for (const MenuItem &item : m_items) {
        if (!item.separator && (item.checked || item.checkable || !item.icon.isNull())) {
            hasLeading = true;
            break;
        }
    }

    for (int index = 0; index < m_items.size(); ++index) {
        const MenuItem &item = m_items.at(index);
        auto *modelItem = new QStandardItem(item.label);
        modelItem->setIcon(item.icon);
        modelItem->setData(item.id, Qt::UserRole);
        modelItem->setData(item.checked, Qt::UserRole + 1);
        modelItem->setData(item.separator, Qt::UserRole + 2);
        modelItem->setData(item.depth, Qt::UserRole + 3);
        modelItem->setData(hasLeading, Qt::UserRole + 4);
        modelItem->setData(item.checkable, Qt::UserRole + 5);
        modelItem->setEnabled(item.enabled && !item.separator);
        if (item.separator)
            modelItem->setSelectable(false);
        m_model->appendRow(modelItem);
    }
    m_listView->setFont(font());
    m_listView->clearSelection();
    m_listView->setCurrentIndex(QModelIndex());
    update();
    emit needsUpdate();
}

QSize PopupMenuView::preferredSize() const
{
    const QFontMetrics metrics(font());
    const int itemH = popupItemHeight(metrics);
    int width = 0;
    int height = 2 * kPopupFrameWidth;
    bool hasLeading = false;
    for (const MenuItem &item : m_items) {
        if (item.separator) {
            height += kPopupSeparatorHeight;
            continue;
        }
        const int indent = item.depth * 12;
        width = qMax(width, metrics.horizontalAdvance(item.label) + indent);
        hasLeading |= item.checked || item.checkable || !item.icon.isNull();
        height += itemH;
    }
    const int leadingWidth = hasLeading ? (4 + kPopupLeadingSlotWidth + 4) : kPopupLeftMargin;
    return QSize(leadingWidth + width + kPopupRightMargin + 2 * kPopupFrameWidth, height);
}

void PopupMenuView::clearHighlight()
{
    m_keyboardNavigation = false;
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
        m_keyboardNavigation = true;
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
        m_keyboardNavigation = true;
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

bool PopupMenuView::scroll(int angleDelta, const QPoint &pos)
{
    const QPoint local = m_listView->viewport()->mapFrom(this, pos);
    QWheelEvent event(local, m_listView->viewport()->mapToGlobal(local), QPoint(), QPoint(0, angleDelta),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(m_listView->viewport(), &event);
    return event.isAccepted();
}

void PopupMenuView::handleMouseMove(const QPoint &pos)
{
    m_keyboardNavigation = false;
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
