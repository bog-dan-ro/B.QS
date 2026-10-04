#pragma once

#include "shell/ShellWidget.hpp"
#include "shell/deskbar/RunningAppsArea.hpp"
#include "shell/statusnotifier/StatusNotifierItemProxy.hpp"

#include <functional>
#include <QIcon>
#include <QList>

namespace bqs::shell {

class AudioApplet;
class ClockApplet;
class DeskbarButton;
class DesktopNotificationApplet;
class StatusNotifierManager;
class SystemMonitorApplet;
class TrayWidget;
struct MenuItem;

class Deskbar final : public ShellWidget
{
    Q_OBJECT

public:
    explicit Deskbar(StatusNotifierManager *statusNotifierManager, QWidget *parent = nullptr);

    static constexpr int kDeskbarMinWidth = 136;
    static constexpr int kDeskbarDefaultMaxWidth = 800;

    void setApplications(const QList<RunningAppsArea::Application> &applications);
    void setMenuOpen(bool open);
    void setOrientation(Qt::Orientation orientation);

    void setPreferredWidth(int width);
    void setMaxWidth(int maxWidth);
    int minWidth() const { return kDeskbarMinWidth; }
    int maxWidth() const { return m_maxWidth; }
    static int defaultMinWidth() { return kDeskbarMinWidth; }

    int preferredWidth() const;
    QSize preferredSize() const;
    QPoint menuAnchor() const;

    bool isPaused() const;
    void setPaused(bool paused);
    TrayWidget *trayWidget() const { return m_tray; }
    SystemMonitorApplet *systemMonitor() const;
    AudioApplet *audioApplet() const;
    DesktopNotificationApplet *notificationApplet() const;
    ClockApplet *clock() const;

Q_SIGNALS:
    void widthChanged(int width);
    void logoClicked();
    void applicationActivated(const QString &applicationId);
    void applicationMenuRequested(const QString &applicationId, const QPoint &position);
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

private:
    DeskbarButton *m_startButton = nullptr;
    TrayWidget *m_tray = nullptr;
    RunningAppsArea *m_apps = nullptr;
    Qt::Orientation m_orientation = Qt::Vertical;
    int m_preferredWidth = kDeskbarMinWidth;
    int m_maxWidth = kDeskbarDefaultMaxWidth;
};

} // namespace bqs::shell
