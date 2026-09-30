#pragma once

#include "shell/deskbar/TrayLayout.hpp"
#include "shell/deskbar/applets/AudioApplet.hpp"
#include "shell/deskbar/applets/ClockApplet.hpp"
#include "shell/deskbar/applets/DesktopNotificationApplet.hpp"
#include "shell/deskbar/applets/SystemMonitorApplet.hpp"
#include "shell/statusnotifier/StatusNotifierItemProxy.hpp"

#include <functional>
#include <QHash>
#include <QIcon>
#include <QWidget>

namespace bqs::shell {

class StatusNotifierManager;
class StatusNotifierWidget;
struct MenuItem;

class TrayWidget final : public QWidget
{
    Q_OBJECT

public:
    explicit TrayWidget(StatusNotifierManager *manager, QWidget *parent = nullptr);

    void setOrientation(Qt::Orientation orientation);
    TrayLayout *trayLayout() const { return m_layout; }
    void addCustomWidget(QWidget *widget, TrayLayout::Anchor anchor = TrayLayout::Anchor::TopLeft, int index = -1);

    bool isPaused() const { return m_paused; }
    void setPaused(bool paused);

    SystemMonitorApplet *systemMonitor() const { return m_systemMonitor; }
    AudioApplet *audioApplet() const { return m_audioApplet; }
    DesktopNotificationApplet *notificationApplet() const { return m_notificationApplet; }
    ClockApplet *clock() const { return m_clock; }

    bool isResizing() const { return m_resizing; }
    bool isGripPosition(const QPoint &pos) const;
    QRect gripRect() const;

Q_SIGNALS:
    void widthChangeRequested(int width);
    void audioManagerRequested(const QPoint &anchor);
    void notificationManagerRequested(const QPoint &anchor);
    void statusItemActivated(bqs::shell::StatusNotifierItemProxy *item);
    void statusMenuRequested(bqs::shell::StatusNotifierItemProxy *item, const QPoint &globalPosition);
    void statusToolTipRequested(bqs::shell::StatusNotifierItemProxy *item, const QPoint &globalPosition);
    void statusToolTipHidden();
    void customMenuRequested(const QList<bqs::shell::MenuItem> &items, const QPoint &anchor, std::function<void(int)> onTriggered);
    void toolTipRequested(const QIcon &icon, const QString &title, const QString &subTitle, const QPoint &anchor);
    void toolTipHidden();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private Q_SLOTS:
    void addItem(bqs::shell::StatusNotifierItemProxy *item);
    void removeItem(bqs::shell::StatusNotifierItemProxy *item);

private:
    TrayLayout *m_layout = nullptr;
    QHash<StatusNotifierItemProxy *, StatusNotifierWidget *> m_statusWidgets;
    SystemMonitorApplet *m_systemMonitor = nullptr;
    AudioApplet *m_audioApplet = nullptr;
    DesktopNotificationApplet *m_notificationApplet = nullptr;
    ClockApplet *m_clock = nullptr;
    Qt::Orientation m_orientation = Qt::Horizontal;
    bool m_resizing = false;
    bool m_paused = false;
    QPoint m_dragStartPos;
    int m_startWidth = 0;
};

} // namespace bqs::shell
