#pragma once

#include "shell/deskbar/applets/DeskbarApplet.hpp"

class QSettings;
class QTimer;

namespace bqs::shell {
struct MenuItem;

struct SystemMetrics
{
    double cpuUsage = 0.0; // 0.0 to 1.0
    double cpuUserUsage = 0.0; // 0.0 to 1.0
    double cpuSystemUsage = 0.0; // 0.0 to 1.0
    int cpuCores = 0;

    double gpuMemUsage = 0.0; // 0.0 to 1.0
    quint64 gpuMemUsedBytes = 0;
    quint64 gpuMemTotalBytes = 0;
    bool hasGpuMem = false;
    bool isWildcat = false;
    quint64 wildcatAllocs = 0;
    quint64 wildcatPeakBlocks = 0;

    double ramUsage = 0.0; // 0.0 to 1.0
    quint64 ramUsedBytes = 0;
    quint64 ramTotalBytes = 0;
    quint64 ramAvailableBytes = 0;
    quint64 ramFreeBytes = 0;
    quint64 swapUsedBytes = 0;
    quint64 swapTotalBytes = 0;
};

class SystemMonitorApplet final : public DeskbarApplet
{
    Q_OBJECT

public:
    enum MenuActionId {
        ActionRefreshNow = 1,
        Interval250ms = 250,
        Interval500ms = 500,
        Interval1000ms = 1000,
        Interval2000ms = 2000,
        Interval5000ms = 5000,
    };

    explicit SystemMonitorApplet(QWidget *parent = nullptr);

    QSize sizeHint() const override;

    const SystemMetrics &metrics() const { return m_metrics; }
    void setMetrics(const SystemMetrics &metrics);

    int updateInterval() const { return m_updateIntervalMs; }
    void setUpdateInterval(int ms);

    void loadSettings();
    void saveSettings() const;
    void setSettings(QSettings *settings);
    QSettings *settings() const { return m_customSettings; }

    void sampleMetrics();

    void setProcPaths(const QString &statPath = QString(),
                      const QString &meminfoPath = QString(),
                      const QString &gpuPath = QString());

    QList<MenuItem> buildMenuItems() const;
    void handleMenuItemTriggered(int id);

    QString toolTipTitle() const;
    QString toolTipDetailedText() const;

    static bool tryReadWildcatState(const QString &path, double &usage, quint64 &usedBytes, quint64 &totalBytes,
                                    quint64 *allocs = nullptr, quint64 *peak = nullptr);
    static bool tryReadDrmVram(const QString &path, double &usage, quint64 &usedBytes, quint64 &totalBytes);

Q_SIGNALS:
    void toolTipRequested(const QPoint &globalPos);
    void toolTipHidden();
    void menuRequested(const QPoint &globalPos);
    void updateIntervalChanged(int ms);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void onPause() override;
    void onResume() override;

private:
    void readCpuUsage(double &usage);
    void readRamUsage(double &usage, quint64 &usedBytes, quint64 &totalBytes);
    void readGpuUsage(double &usage, quint64 &usedBytes, quint64 &totalBytes, bool &hasGpu);
    void updateToolTip();

    SystemMetrics m_metrics;
    QTimer *m_timer = nullptr;

    QString m_statPath;
    QString m_meminfoPath;
    QString m_gpuPath;

    int m_updateIntervalMs = 1000;
    QSettings *m_customSettings = nullptr;
    bool m_isHovered = false;
    QPoint m_lastGlobalPos;

    quint64 m_prevTotalTime = 0;
    quint64 m_prevBusyTime = 0;
    quint64 m_prevUserTime = 0;
    quint64 m_prevSystemTime = 0;
    bool m_hasPrevCpu = false;
};

} // namespace bqs::shell
