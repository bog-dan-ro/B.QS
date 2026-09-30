#include "shell/deskbar/TrayWidget.hpp"

#include "decorations/BeLook.hpp"
#include "shell/MenuView.hpp"
#include "shell/deskbar/status/StatusNotifierWidget.hpp"
#include "shell/statusnotifier/StatusNotifierManager.hpp"

#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>
#include <QTime>

namespace bqs::shell {
namespace {

constexpr int kGripExtent = 9;

void paintKnobble(QPainter *painter, const QPoint &position)
{
    painter->fillRect(QRect(position, QSize(2, 2)), look::shadow(look::deskbarTray()));
    painter->fillRect(QRect(position, QSize(1, 1)), look::light(look::deskbarTray()));
}

} // namespace

TrayWidget::TrayWidget(StatusNotifierManager *manager, QWidget *parent) : QWidget(parent)
{
    setMouseTracking(true);
    m_layout = new TrayLayout(this);
    m_layout->setContentsMargins(4 + kGripExtent, 0, 7, 1);
    m_layout->setSpacing(2);
    setMinimumHeight(21);

    m_systemMonitor = new SystemMonitorApplet(this);
    m_layout->addWidget(m_systemMonitor, TrayLayout::Anchor::TopLeft, 0);

    connect(m_systemMonitor, &SystemMonitorApplet::menuRequested, this, [this](const QPoint &pos) {
        emit customMenuRequested(m_systemMonitor->buildMenuItems(), pos, [this](int id) {
            m_systemMonitor->handleMenuItemTriggered(id);
        });
    });
    connect(m_systemMonitor, &SystemMonitorApplet::toolTipRequested, this, [this](const QPoint &pos) {
        emit toolTipRequested(QIcon(), m_systemMonitor->toolTipTitle(), m_systemMonitor->toolTipDetailedText(), pos);
    });
    connect(m_systemMonitor, &SystemMonitorApplet::toolTipHidden, this, &TrayWidget::toolTipHidden);

    m_audioApplet = new AudioApplet(nullptr, this);
    m_layout->addWidget(m_audioApplet, TrayLayout::Anchor::TopLeft, 1);

    connect(m_audioApplet, &AudioApplet::audioManagerRequested, this, &TrayWidget::audioManagerRequested);
    connect(m_audioApplet, &AudioApplet::toolTipRequested, this, &TrayWidget::toolTipRequested);
    connect(m_audioApplet, &AudioApplet::toolTipHidden, this, &TrayWidget::toolTipHidden);
    connect(m_audioApplet, &AudioApplet::customMenuRequested, this, &TrayWidget::customMenuRequested);

    m_notificationApplet = new DesktopNotificationApplet(nullptr, this);
    m_layout->addWidget(m_notificationApplet, TrayLayout::Anchor::TopLeft, 2);

    connect(m_notificationApplet, &DesktopNotificationApplet::notificationManagerRequested, this, &TrayWidget::notificationManagerRequested);
    connect(m_notificationApplet, &DesktopNotificationApplet::toolTipRequested, this, &TrayWidget::toolTipRequested);
    connect(m_notificationApplet, &DesktopNotificationApplet::toolTipHidden, this, &TrayWidget::toolTipHidden);
    connect(m_notificationApplet, &DesktopNotificationApplet::customMenuRequested, this, &TrayWidget::customMenuRequested);

    m_clock = new ClockApplet(this);
    m_layout->addWidget(m_clock, TrayLayout::Anchor::TopRight, 0);

    if (manager) {
        connect(manager, &StatusNotifierManager::itemAdded, this, &TrayWidget::addItem);
        connect(manager, &StatusNotifierManager::itemRemoved, this, &TrayWidget::removeItem);
        for (StatusNotifierItemProxy *item : manager->items())
            addItem(item);
    }
}

void TrayWidget::setOrientation(Qt::Orientation orientation)
{
    m_orientation = orientation;
    if (orientation == Qt::Horizontal)
        m_layout->setContentsMargins(4 + kGripExtent, 0, 7, 1);
    else
        m_layout->setContentsMargins(4, 1 + kGripExtent, 7, 1);
    updateGeometry();
    update();
}

void TrayWidget::setPaused(bool paused)
{
    if (m_paused == paused)
        return;
    m_paused = paused;
    const auto applets = findChildren<DeskbarApplet *>();
    for (DeskbarApplet *applet : applets)
        applet->setPaused(paused);
}

void TrayWidget::addCustomWidget(QWidget *widget, TrayLayout::Anchor anchor, int index)
{
    if (auto *applet = qobject_cast<DeskbarApplet *>(widget))
        applet->setPaused(m_paused);
    m_layout->addWidget(widget, anchor, index);
    updateGeometry();
    update();
}

void TrayWidget::addItem(StatusNotifierItemProxy *item)
{
    if (m_statusWidgets.contains(item))
        return;
    auto *widget = new StatusNotifierWidget(item, this);
    connect(widget, &StatusNotifierWidget::activated, this, &TrayWidget::statusItemActivated);
    connect(widget, &StatusNotifierWidget::menuRequested, this, &TrayWidget::statusMenuRequested);
    connect(widget, &StatusNotifierWidget::toolTipRequested, this, &TrayWidget::statusToolTipRequested);
    connect(widget, &StatusNotifierWidget::toolTipHidden, this, &TrayWidget::statusToolTipHidden);
    m_statusWidgets.insert(item, widget);
    m_layout->addWidget(widget, TrayLayout::Anchor::Flow);
    updateGeometry();
    update();
}

void TrayWidget::removeItem(StatusNotifierItemProxy *item)
{
    auto *widget = m_statusWidgets.take(item);
    if (widget) {
        m_layout->removeWidget(widget);
        delete widget;
        updateGeometry();
        update();
    }
}

void TrayWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.fillRect(rect(), look::deskbarTray());
    painter.fillRect(QRect(rect().left(), rect().bottom(), rect().width(), 1), look::deskbarTraySeparator());
    painter.fillRect(QRect(rect().right(), rect().top(), 1, rect().height()), look::frameEdge());

    if (m_orientation == Qt::Horizontal) {
        for (int y = 4; y + 1 < height() - 3; y += 4) {
            paintKnobble(&painter, QPoint(3, y));
            paintKnobble(&painter, QPoint(7, y));
        }
    } else {
        for (int x = 4; x + 1 < width() - 3; x += 4) {
            paintKnobble(&painter, QPoint(x, 3));
            paintKnobble(&painter, QPoint(x, 7));
        }
    }
}


QRect TrayWidget::gripRect() const
{
    if (m_orientation == Qt::Horizontal)
        return QRect(0, 0, 4 + kGripExtent, height());
    return QRect(0, 0, width(), 1 + kGripExtent);
}

bool TrayWidget::isGripPosition(const QPoint &pos) const
{
    return gripRect().contains(pos);
}

void TrayWidget::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && isGripPosition(event->position().toPoint())) {
        m_resizing = true;
        m_dragStartPos = event->globalPosition().toPoint();
        m_startWidth = parentWidget() ? parentWidget()->width() : width();
        setCursor(m_orientation == Qt::Horizontal ? Qt::SizeHorCursor : Qt::SizeVerCursor);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void TrayWidget::mouseMoveEvent(QMouseEvent *event)
{
    if (m_resizing) {
        if (m_orientation == Qt::Horizontal) {
            const int deltaX = event->globalPosition().toPoint().x() - m_dragStartPos.x();
            const int newWidth = m_startWidth - deltaX;
            emit widthChangeRequested(newWidth);
        }
        event->accept();
        return;
    }

    if (isGripPosition(event->position().toPoint())) {
        setCursor(m_orientation == Qt::Horizontal ? Qt::SizeHorCursor : Qt::SizeVerCursor);
    } else {
        unsetCursor();
    }
    QWidget::mouseMoveEvent(event);
}

void TrayWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_resizing && event->button() == Qt::LeftButton) {
        m_resizing = false;
        if (!isGripPosition(event->position().toPoint()))
            unsetCursor();
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void TrayWidget::leaveEvent(QEvent *event)
{
    if (!m_resizing)
        unsetCursor();
    QWidget::leaveEvent(event);
}

} // namespace bqs::shell
