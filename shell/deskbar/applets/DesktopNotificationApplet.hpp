#pragma once

#include "shell/deskbar/applets/DeskbarApplet.hpp"
#include "shell/notifications/NotificationService.hpp"
#include "shell/MenuView.hpp"

#include <functional>
#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>

namespace bqs::shell {

class DesktopNotificationApplet final : public DeskbarApplet
{
    Q_OBJECT

public:
    enum MenuActionId {
        ActionToggleDnd = 1,
        ActionClearAll = 2,
        ActionOpenManager = 3,
    };

    explicit DesktopNotificationApplet(notifications::NotificationService *service = nullptr,
                                      QWidget *parent = nullptr);
    ~DesktopNotificationApplet() override = default;

    QSize sizeHint() const override;

    notifications::NotificationService *service() const { return m_service; }
    void setService(notifications::NotificationService *service);

    bool isRinging() const { return m_ringPhase > 0.0; }
    qreal ringPhase() const { return m_ringPhase; }

    QString toolTipTitle() const;
    QString toolTipDetailedText() const;
    QIcon toolTipIcon() const;

    QList<MenuItem> buildMenuItems() const;
    void handleMenuItemTriggered(int id);

Q_SIGNALS:
    void notificationManagerRequested(const QPoint &anchor);
    void toolTipRequested(const QIcon &icon, const QString &title, const QString &text, const QPoint &anchor);
    void toolTipHidden();
    void customMenuRequested(const QList<bqs::shell::MenuItem> &items, const QPoint &anchor, std::function<void(int)> onTriggered);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void onPause() override;
    void onResume() override;

private Q_SLOTS:
    void onAnimationTick();

private:
    void updateToolTip();
    void startRinging();
    void stopRinging();

    QPointer<notifications::NotificationService> m_service;
    QTimer m_tickTimer;
    QElapsedTimer m_animationTimer;
    qreal m_ringPhase = 0.0;
    QPoint m_lastGlobalPos;
    bool m_hovered = false;
    Qt::MouseButton m_pressedButton = Qt::NoButton;
};

} // namespace bqs::shell
