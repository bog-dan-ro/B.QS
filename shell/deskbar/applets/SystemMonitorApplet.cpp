#include "shell/deskbar/applets/SystemMonitorApplet.hpp"

#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace bqs::shell {

namespace {

constexpr int kMeterWidth = 7;
constexpr int kMeterGap = 2;
constexpr int kMeterCount = 3;
constexpr int kTotalWidth = kMeterCount * kMeterWidth + (kMeterCount - 1) * kMeterGap; // 25 px

QString formatBytes(quint64 bytes)
{
    constexpr quint64 KiB = 1024ULL;
    constexpr quint64 MiB = 1024ULL * KiB;
    constexpr quint64 GiB = 1024ULL * MiB;
    if (bytes >= GiB)
        return QStringLiteral("%1 GiB").arg(double(bytes) / double(GiB), 0, 'f', 1);
    if (bytes >= MiB)
        return QStringLiteral("%1 MiB").arg(double(bytes) / double(MiB), 0, 'f', 1);
    if (bytes >= KiB)
        return QStringLiteral("%1 KiB").arg(double(bytes) / double(KiB), 0, 'f', 1);
    return QStringLiteral("%1 B").arg(bytes);
}

quint64 parseKbValue(const QByteArray &line)
{
    // Format: "Key:        12345 kB"
    const int colonIdx = line.indexOf(':');
    if (colonIdx < 0)
        return 0;
    const QByteArray rest = line.mid(colonIdx + 1).trimmed();
    const int spaceIdx = rest.indexOf(' ');
    const QByteArray numStr = spaceIdx > 0 ? rest.left(spaceIdx) : rest;
    return numStr.toULongLong();
}

} // namespace

SystemMonitorApplet::SystemMonitorApplet(QWidget *parent) : DeskbarApplet(parent)
{
    setFixedHeight(20);
    setMinimumWidth(kTotalWidth);

    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    m_timer->setTimerType(Qt::TimerType::CoarseTimer);
    connect(m_timer, &QTimer::timeout, this, [this] {
        sampleMetrics();
        update();
    });

    sampleMetrics();
    m_timer->start();
}

QSize SystemMonitorApplet::sizeHint() const
{
    return QSize(kTotalWidth + 2, 20);
}

void SystemMonitorApplet::setMetrics(const SystemMetrics &metrics)
{
    m_metrics = metrics;
    updateToolTip();
    update();
}

void SystemMonitorApplet::setProcPaths(const QString &statPath,
                                      const QString &meminfoPath,
                                      const QString &gpuPath)
{
    m_statPath = statPath;
    m_meminfoPath = meminfoPath;
    m_gpuPath = gpuPath;
    m_hasPrevCpu = false;
    sampleMetrics();
    update();
}

void SystemMonitorApplet::sampleMetrics()
{
    readCpuUsage(m_metrics.cpuUsage);
    readRamUsage(m_metrics.ramUsage, m_metrics.ramUsedBytes, m_metrics.ramTotalBytes);
    readGpuUsage(m_metrics.gpuMemUsage, m_metrics.gpuMemUsedBytes, m_metrics.gpuMemTotalBytes, m_metrics.hasGpuMem);
    updateToolTip();
}

void SystemMonitorApplet::readCpuUsage(double &usage)
{
    QFile file(m_statPath.isEmpty() ? QStringLiteral("/proc/stat") : m_statPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return;

    const QByteArray line = file.readLine();
    file.close();

    if (!line.startsWith("cpu "))
        return;

    const QList<QByteArray> parts = line.simplified().split(' ');
    if (parts.size() < 5)
        return;

    const quint64 user = parts.value(1).toULongLong();
    const quint64 nice = parts.value(2).toULongLong();
    const quint64 system = parts.value(3).toULongLong();
    const quint64 idle = parts.value(4).toULongLong();
    const quint64 iowait = parts.size() > 5 ? parts.value(5).toULongLong() : 0;
    const quint64 irq = parts.size() > 6 ? parts.value(6).toULongLong() : 0;
    const quint64 softirq = parts.size() > 7 ? parts.value(7).toULongLong() : 0;
    const quint64 steal = parts.size() > 8 ? parts.value(8).toULongLong() : 0;

    const quint64 idleTime = idle + iowait;
    const quint64 totalTime = user + nice + system + idle + iowait + irq + softirq + steal;
    const quint64 busyTime = totalTime > idleTime ? (totalTime - idleTime) : 0;

    if (m_hasPrevCpu) {
        const quint64 deltaTotal = totalTime > m_prevTotalTime ? (totalTime - m_prevTotalTime) : 0;
        const quint64 deltaBusy = busyTime > m_prevBusyTime ? (busyTime - m_prevBusyTime) : 0;
        if (deltaTotal > 0)
            usage = std::clamp(double(deltaBusy) / double(deltaTotal), 0.0, 1.0);
    }
    m_prevTotalTime = totalTime;
    m_prevBusyTime = busyTime;
    m_hasPrevCpu = true;
}

void SystemMonitorApplet::readRamUsage(double &usage, quint64 &usedBytes, quint64 &totalBytes)
{
    QFile file(m_meminfoPath.isEmpty() ? QStringLiteral("/proc/meminfo") : m_meminfoPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return;

    quint64 memTotalKb = 0;
    quint64 memAvailableKb = 0;
    quint64 memFreeKb = 0;
    quint64 buffersKb = 0;
    quint64 cachedKb = 0;
    bool hasAvailable = false;

    while (!file.atEnd()) {
        const QByteArray line = file.readLine();
        if (line.startsWith("MemTotal:")) {
            memTotalKb = parseKbValue(line);
        } else if (line.startsWith("MemAvailable:")) {
            memAvailableKb = parseKbValue(line);
            hasAvailable = true;
        } else if (line.startsWith("MemFree:")) {
            memFreeKb = parseKbValue(line);
        } else if (line.startsWith("Buffers:")) {
            buffersKb = parseKbValue(line);
        } else if (line.startsWith("Cached:")) {
            cachedKb = parseKbValue(line);
        }
    }
    file.close();

    if (memTotalKb == 0)
        return;

    quint64 usedKb = 0;
    if (hasAvailable) {
        usedKb = memTotalKb > memAvailableKb ? (memTotalKb - memAvailableKb) : 0;
    } else {
        const quint64 freeTotal = memFreeKb + buffersKb + cachedKb;
        usedKb = memTotalKb > freeTotal ? (memTotalKb - freeTotal) : 0;
    }

    totalBytes = memTotalKb * 1024ULL;
    usedBytes = usedKb * 1024ULL;
    usage = std::clamp(double(usedBytes) / double(totalBytes), 0.0, 1.0);
}

void SystemMonitorApplet::readGpuUsage(double &usage, quint64 &usedBytes, quint64 &totalBytes, bool &hasGpu)
{
    QString gpuPath = m_gpuPath;
    if (gpuPath.isEmpty() && qEnvironmentVariableIsSet("BQS_GPU_MEM_FILE"))
        gpuPath = qEnvironmentVariable("BQS_GPU_MEM_FILE");

    if (!gpuPath.isEmpty()) {
        if (tryReadWildcatState(gpuPath, usage, usedBytes, totalBytes)) {
            hasGpu = true;
            return;
        }
        if (tryReadDrmVram(gpuPath, usage, usedBytes, totalBytes)) {
            hasGpu = true;
            return;
        }
    }

    // Check XVR-1200 / Wildcat debugfs
    for (const char *path : { "/sys/kernel/debug/dri/0/wildcat_state",
                              "/sys/kernel/debug/dri/1/wildcat_state",
                              "/sys/kernel/debug/dri/128/wildcat_state" }) {
        if (tryReadWildcatState(QString::fromLatin1(path), usage, usedBytes, totalBytes)) {
            hasGpu = true;
            return;
        }
    }

    // Check Linux DRM sysfs
    for (int card = 0; card < 4; ++card) {
        const QString dir = QStringLiteral("/sys/class/drm/card%1/device").arg(card);
        const QString usedFile = dir + QStringLiteral("/mem_info_vram_used");
        const QString totalFile = dir + QStringLiteral("/mem_info_vram_total");
        if (QFile::exists(usedFile) && QFile::exists(totalFile)) {
            if (tryReadDrmVram(dir, usage, usedBytes, totalBytes)) {
                hasGpu = true;
                return;
            }
        }
    }

    hasGpu = false;
    usage = 0.0;
    usedBytes = 0;
    totalBytes = 0;
}

bool SystemMonitorApplet::tryReadWildcatState(const QString &path, double &usage, quint64 &usedBytes, quint64 &totalBytes)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;

    // Pattern: "tex_blocks        %u total, %u free, ..."
    while (!file.atEnd()) {
        const QByteArray line = file.readLine();
        if (line.startsWith("tex_blocks")) {
            const int totalIdx = line.indexOf(" total");
            const int freeIdx = line.indexOf(" free");
            if (totalIdx > 0 && freeIdx > totalIdx) {
                const QByteArray beforeTotal = line.left(totalIdx).trimmed();
                const int lastSpace = beforeTotal.lastIndexOf(' ');
                const quint64 totalBlocks = beforeTotal.mid(lastSpace + 1).toULongLong();

                const int commaIdx = line.indexOf(',', totalIdx);
                if (commaIdx > 0 && commaIdx < freeIdx) {
                    const QByteArray between = line.mid(commaIdx + 1, freeIdx - commaIdx - 1).trimmed();
                    const quint64 freeBlocks = between.toULongLong();

                    if (totalBlocks > 0) {
                        const quint64 usedBlocks = totalBlocks > freeBlocks ? (totalBlocks - freeBlocks) : 0;
                        totalBytes = totalBlocks * 2048ULL;
                        usedBytes = usedBlocks * 2048ULL;
                        usage = std::clamp(double(usedBytes) / double(totalBytes), 0.0, 1.0);
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

bool SystemMonitorApplet::tryReadDrmVram(const QString &dirOrFile, double &usage, quint64 &usedBytes, quint64 &totalBytes)
{
    QString usedFile = dirOrFile;
    QString totalFile = dirOrFile;
    const QFileInfo fi(dirOrFile);
    if (fi.isDir()) {
        usedFile = dirOrFile + QStringLiteral("/mem_info_vram_used");
        totalFile = dirOrFile + QStringLiteral("/mem_info_vram_total");
    }
    QFile uf(usedFile);
    QFile tf(totalFile);
    if (uf.open(QIODevice::ReadOnly) && tf.open(QIODevice::ReadOnly)) {
        usedBytes = uf.readAll().trimmed().toULongLong();
        totalBytes = tf.readAll().trimmed().toULongLong();
        if (totalBytes > 0) {
            usage = std::clamp(double(usedBytes) / double(totalBytes), 0.0, 1.0);
            return true;
        }
    }
    return false;
}

void SystemMonitorApplet::updateToolTip()
{
    QString tip;
    tip += QStringLiteral("CPU: %1%\n").arg(qRound(m_metrics.cpuUsage * 100.0));
    if (m_metrics.hasGpuMem && m_metrics.gpuMemTotalBytes > 0) {
        tip += QStringLiteral("GPU Mem: %1 / %2 (%3%)\n")
            .arg(formatBytes(m_metrics.gpuMemUsedBytes),
                 formatBytes(m_metrics.gpuMemTotalBytes))
            .arg(qRound(m_metrics.gpuMemUsage * 100.0));
    } else {
        tip += QStringLiteral("GPU Mem: N/A\n");
    }
    if (m_metrics.ramTotalBytes > 0) {
        tip += QStringLiteral("RAM: %1 / %2 (%3%)")
            .arg(formatBytes(m_metrics.ramUsedBytes),
                 formatBytes(m_metrics.ramTotalBytes))
            .arg(qRound(m_metrics.ramUsage * 100.0));
    }
    setToolTip(tip);
}

void SystemMonitorApplet::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, false);

    const int h = height();
    const int w = width();

    const int meterHeight = (std::min)(h, 18);
    const int startY = (h > meterHeight) ? (h - meterHeight) / 2 : 0;
    const int startX = (w > kTotalWidth) ? (w - kTotalWidth) / 2 : 0;

    const double values[kMeterCount] = {
        m_metrics.cpuUsage,
        m_metrics.gpuMemUsage,
        m_metrics.ramUsage
    };

    const QColor colors[kMeterCount] = {
        QColor(115, 115, 245), // CPU blue
        QColor(171, 130, 194), // GPU lilac/purple
        QColor(80, 200, 120)   // RAM green
    };

    const QColor bgColor(54, 54, 81); // Dark navy
    const QColor borderColor(0, 0, 0); // Black

    for (int i = 0; i < kMeterCount; ++i) {
        const int mx = startX + i * (kMeterWidth + kMeterGap);
        const QRect meterRect(mx, startY, kMeterWidth, meterHeight);

        // 1px black border
        painter.setPen(borderColor);
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(meterRect.adjusted(0, 0, -1, -1));

        // Inner dark background
        const QRect inner = meterRect.adjusted(1, 1, -1, -1);
        painter.fillRect(inner, bgColor);

        // Value bar filling from bottom up
        const double val = values[i];
        const int fillH = std::clamp(int(std::round(val * inner.height())), 0, inner.height());
        if (fillH > 0) {
            const QRect fillRect(inner.x(), inner.bottom() - fillH + 1, inner.width(), fillH);
            painter.fillRect(fillRect, colors[i]);
        }
    }
}

void SystemMonitorApplet::onPause()
{
    m_timer->stop();
}

void SystemMonitorApplet::onResume()
{
    sampleMetrics();
    update();
    m_timer->start();
}

} // namespace bqs::shell
