#pragma once

#include "shell/deskbar/applets/DeskbarApplet.hpp"

class QTimer;

namespace bqs::shell {

struct SystemMetrics
{
    double cpuUsage = 0.0; // 0.0 to 1.0
    double gpuMemUsage = 0.0; // 0.0 to 1.0
    quint64 gpuMemUsedBytes = 0;
    quint64 gpuMemTotalBytes = 0;
    bool hasGpuMem = false;
    double ramUsage = 0.0; // 0.0 to 1.0
    quint64 ramUsedBytes = 0;
    quint64 ramTotalBytes = 0;
};

class SystemMonitorApplet final : public DeskbarApplet
{
    Q_OBJECT

public:
    explicit SystemMonitorApplet(QWidget *parent = nullptr);

    QSize sizeHint() const override;

    const SystemMetrics &metrics() const { return m_metrics; }
    void setMetrics(const SystemMetrics &metrics);

    void sampleMetrics();

    void setProcPaths(const QString &statPath = QString(),
                      const QString &meminfoPath = QString(),
                      const QString &gpuPath = QString());

    static bool tryReadWildcatState(const QString &path, double &usage, quint64 &usedBytes, quint64 &totalBytes);
    static bool tryReadDrmVram(const QString &path, double &usage, quint64 &usedBytes, quint64 &totalBytes);

protected:
    void paintEvent(QPaintEvent *event) override;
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

    quint64 m_prevTotalTime = 0;
    quint64 m_prevBusyTime = 0;
    bool m_hasPrevCpu = false;
};

} // namespace bqs::shell
