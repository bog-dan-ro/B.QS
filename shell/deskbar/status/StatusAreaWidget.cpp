#include "shell/deskbar/status/StatusAreaWidget.hpp"

#include "shell/deskbar/status/StatusNotifierWidget.hpp"
#include "shell/statusnotifier/StatusNotifierManager.hpp"

#include <QBoxLayout>

namespace bqs::shell {

StatusAreaWidget::StatusAreaWidget(StatusNotifierManager *manager, QWidget *parent) : QWidget(parent)
{
    m_layout = new QBoxLayout(QBoxLayout::LeftToRight, this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(1);
    if (manager) {
        connect(manager, &StatusNotifierManager::itemAdded, this, &StatusAreaWidget::addItem);
        connect(manager, &StatusNotifierManager::itemRemoved, this, &StatusAreaWidget::removeItem);
        for (StatusNotifierItemProxy *item : manager->items())
            addItem(item);
    }
}

void StatusAreaWidget::setOrientation(Qt::Orientation orientation)
{
    m_layout->setDirection(orientation == Qt::Horizontal ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
}

void StatusAreaWidget::addItem(StatusNotifierItemProxy *item)
{
    if (m_widgets.contains(item))
        return;
    auto *widget = new StatusNotifierWidget(item, this);
    connect(widget, &StatusNotifierWidget::activated, this, &StatusAreaWidget::itemActivated);
    connect(widget, &StatusNotifierWidget::menuRequested, this, &StatusAreaWidget::menuRequested);
    connect(widget, &StatusNotifierWidget::toolTipRequested, this, &StatusAreaWidget::toolTipRequested);
    connect(widget, &StatusNotifierWidget::toolTipHidden, this, &StatusAreaWidget::toolTipHidden);
    m_widgets.insert(item, widget);
    m_layout->addWidget(widget);
    updateGeometry();
    if (parentWidget())
        parentWidget()->update();
}

void StatusAreaWidget::removeItem(StatusNotifierItemProxy *item)
{
    delete m_widgets.take(item);
    updateGeometry();
    if (parentWidget())
        parentWidget()->update();
}

} // namespace bqs::shell
