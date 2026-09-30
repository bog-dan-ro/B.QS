#include "shell/deskbar/applets/DesktopNotificationApplet.hpp"

#include "decorations/BeLook.hpp"
#include "shell/notifications/NotificationIcon.hpp"

#include <QMouseEvent>
#include <QPainter>

namespace bqs::shell {

DesktopNotificationApplet::DesktopNotificationApplet(notifications::NotificationService *service, QWidget *parent)
    : DeskbarApplet(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setAccessibleName(tr("Notifications"));

    connect(&m_tickTimer, &QTimer::timeout, this, &DesktopNotificationApplet::onAnimationTick);

    setService(service ? service : notifications::NotificationService::instance());
}

void DesktopNotificationApplet::setService(notifications::NotificationService *service)
{
    if (m_service == service)
        return;

    if (m_service)
        m_service->disconnect(this);

    m_service = service;

    if (m_service) {
        connect(m_service, &notifications::NotificationService::notificationAdded, this, [this](const notifications::DesktopNotification &) {
            if (!m_service->doNotDisturb()) {
                startRinging();
            } else {
                update();
                if (m_hovered)
                    updateToolTip();
            }
        });
        connect(m_service, &notifications::NotificationService::doNotDisturbChanged, this, [this](bool dnd) {
            if (dnd)
                stopRinging();
            update();
            if (m_hovered)
                updateToolTip();
        });
        connect(m_service, &notifications::NotificationService::notificationClosed, this, [this] {
            update();
            if (m_hovered)
                updateToolTip();
        });
        connect(m_service, &notifications::NotificationService::notificationUpdated, this, [this] {
            update();
            if (m_hovered)
                updateToolTip();
        });
        connect(m_service, &notifications::NotificationService::notificationsCleared, this, [this] {
            stopRinging();
            update();
            if (m_hovered)
                updateToolTip();
        });
        connect(m_service, &notifications::NotificationService::unreadCountChanged, this, [this] {
            update();
            if (m_hovered)
                updateToolTip();
        });
    }

    update();
}

QSize DesktopNotificationApplet::sizeHint() const
{
    return QSize(20, 20);
}

void DesktopNotificationApplet::onPause()
{
    if (m_tickTimer.isActive())
        m_tickTimer.stop();
}

void DesktopNotificationApplet::onResume()
{
    if (m_ringPhase > 0.0 && !m_tickTimer.isActive())
        m_tickTimer.start(33);
    update();
}

void DesktopNotificationApplet::startRinging()
{
    if (isPaused() || (m_service && m_service->doNotDisturb()))
        return;

    m_animationTimer.start();
    m_ringPhase = 0.001;
    if (!m_tickTimer.isActive())
        m_tickTimer.start(33);
    update();
    if (m_hovered)
        updateToolTip();
}

void DesktopNotificationApplet::stopRinging()
{
    m_tickTimer.stop();
    m_ringPhase = 0.0;
    m_animationTimer.invalidate();
    update();
    if (m_hovered)
        updateToolTip();
}

void DesktopNotificationApplet::onAnimationTick()
{
    if (!m_animationTimer.isValid()) {
        stopRinging();
        return;
    }

    const qint64 elapsed = m_animationTimer.elapsed();
    if (elapsed >= 2000) {
        stopRinging();
    } else {
        m_ringPhase = static_cast<qreal>(elapsed) / 2000.0;
        update();
        if (m_hovered)
            updateToolTip();
    }
}

void DesktopNotificationApplet::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);

    if (m_hovered) {
        painter.fillRect(rect(), look::tint(look::deskbarTray(), 0.94));
    }

    const bool dnd = m_service ? m_service->doNotDisturb() : false;
    const bool hasUnread = m_service ? (m_service->unreadCount() > 0) : false;

    notifications::NotificationIcon::paintBell(&painter, rect().adjusted(2, 2, -2, -2),
                                               dnd, m_ringPhase, hasUnread, look::text());
}

void DesktopNotificationApplet::mousePressEvent(QMouseEvent *event)
{
    m_lastGlobalPos = event->globalPosition().toPoint();
    m_pressedButton = event->button();
    event->accept();
}

void DesktopNotificationApplet::mouseReleaseEvent(QMouseEvent *event)
{
    m_lastGlobalPos = event->globalPosition().toPoint();
    if (m_pressedButton == event->button()) {
        if (event->button() == Qt::LeftButton) {
            emit notificationManagerRequested(m_lastGlobalPos);
        } else if (event->button() == Qt::MiddleButton) {
            if (m_service) {
                m_service->setDoNotDisturb(!m_service->doNotDisturb());
                update();
                if (m_hovered)
                    updateToolTip();
            }
        } else if (event->button() == Qt::RightButton) {
            emit customMenuRequested(buildMenuItems(), m_lastGlobalPos, [this](int id) {
                handleMenuItemTriggered(id);
            });
        }
        event->accept();
    }
    m_pressedButton = Qt::NoButton;
}

void DesktopNotificationApplet::mouseMoveEvent(QMouseEvent *event)
{
    DeskbarApplet::mouseMoveEvent(event);
    m_lastGlobalPos = event->globalPosition().toPoint();
    if (!m_hovered) {
        m_hovered = true;
        update();
    }
    updateToolTip();
}

void DesktopNotificationApplet::leaveEvent(QEvent *event)
{
    DeskbarApplet::leaveEvent(event);
    if (m_hovered) {
        m_hovered = false;
        m_lastGlobalPos = QPoint();
        update();
        emit toolTipHidden();
    }
}

QString DesktopNotificationApplet::toolTipTitle() const
{
    return tr("Notifications");
}

QString DesktopNotificationApplet::toolTipDetailedText() const
{
    const bool dnd = m_service ? m_service->doNotDisturb() : false;
    const int count = m_service ? m_service->unreadCount() : 0;

    if (dnd) {
        if (count > 0)
            return tr("Do not disturb (%1 unread)").arg(count);
        return tr("Do not disturb");
    }

    if (count == 0)
        return tr("No unread notifications");
    if (count == 1)
        return tr("1 unread notification");
    return tr("%1 unread notifications").arg(count);
}

QIcon DesktopNotificationApplet::toolTipIcon() const
{
    const bool dnd = m_service ? m_service->doNotDisturb() : false;
    const int count = m_service ? m_service->unreadCount() : 0;
    return notifications::NotificationIcon::bellIcon(dnd, isRinging(), count > 0, 20, look::text());
}

void DesktopNotificationApplet::updateToolTip()
{
    QPoint anchor = m_lastGlobalPos;
    if (anchor.isNull())
        anchor = mapToGlobal(QPoint(width() / 2, height()));
    emit toolTipRequested(toolTipIcon(), toolTipTitle(), toolTipDetailedText(), anchor);
}

QList<MenuItem> DesktopNotificationApplet::buildMenuItems() const
{
    QList<MenuItem> items;
    const bool dnd = m_service ? m_service->doNotDisturb() : false;
    const int count = m_service ? m_service->count() : 0;

    items.append(MenuItem::action(tr("Do not disturb"), ActionToggleDnd, true, dnd, 0, {}, true));
    items.append(MenuItem::divider());
    items.append(MenuItem::action(tr("Clear all notifications"), ActionClearAll, count > 0));
    items.append(MenuItem::divider());
    items.append(MenuItem::action(tr("Notifications..."), ActionOpenManager, true));

    return items;
}

void DesktopNotificationApplet::handleMenuItemTriggered(int id)
{
    switch (id) {
    case ActionToggleDnd:
        if (m_service)
            m_service->setDoNotDisturb(!m_service->doNotDisturb());
        break;
    case ActionClearAll:
        if (m_service)
            m_service->clearAll();
        break;
    case ActionOpenManager:
        emit notificationManagerRequested(mapToGlobal(QPoint(0, height())));
        break;
    default:
        break;
    }

    update();
    if (m_hovered)
        updateToolTip();
}

} // namespace bqs::shell
