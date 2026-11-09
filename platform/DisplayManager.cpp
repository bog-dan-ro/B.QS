#include "platform/DisplayManager.hpp"

#include <QSettings>
#include <QSet>
#include <algorithm>
#include <limits>

namespace bqs::platform {
namespace {
bool fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}
}

DisplayManager::DisplayManager(QObject *parent, const QString &settingsFile)
    : QObject(parent), m_settingsFile(settingsFile)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        QString error;
        if (!revert(&error))
            emit recoveryFailed(error);
    });
}

QString DisplayManager::settingsFile() const
{
    if (!m_settingsFile.isEmpty())
        return m_settingsFile;
    const QString override = qEnvironmentVariable("BQS_SETTINGS_FILE");
    return override.isEmpty() ? QSettings().fileName() : override;
}

DisplayManager::Configurations DisplayManager::configurations() const
{
    Configurations result;
    for (const Display &display : m_displays)
        result.append(display.configuration);
    return result;
}

void DisplayManager::setDisplays(const QList<Display> &displays)
{
    // A topology change invalidates a preview snapshot (e.g. an unplugged screen).
    m_timer.stop();
    m_previous.clear();
    m_displays = displays;
    emit changed();
    emit previewChanged();
}

void DisplayManager::updateMode(const QString &id, const QWaylandOutputMode &mode)
{
    if (!mode.isValid())
        return;
    for (Display &display : m_displays) {
        if (display.configuration.id != id || display.configuration.mode == mode)
            continue;
        const QRect previous = display.configuration.geometry();
        display.configuration.mode = mode;
        if (display.resizable) {
            const QSize delta = display.configuration.geometry().size() - previous.size();
            for (Display &other : m_displays) {
                if (&other == &display || !other.configuration.enabled)
                    continue;
                auto &position = other.configuration.position;
                if (position.x() >= previous.right() + 1)
                    position.rx() += delta.width();
                if (position.y() >= previous.bottom() + 1)
                    position.ry() += delta.height();
            }
        }
        if (!display.modes.contains(mode))
            display.modes.append(mode);
        emit changed();
        return;
    }
}

bool DisplayManager::validate(const QList<Display> &displays, const Configurations &configurations, QString *error)
{
    if (configurations.size() != displays.size())
        return fail(error, tr("The connected displays changed. Reopen display settings."));
    QSet<QString> seen;
    int enabled = 0;
    int primary = 0;
    for (const auto &configuration : configurations) {
        const auto found = std::find_if(displays.cbegin(), displays.cend(), [&](const Display &d) {
            return d.configuration.id == configuration.id;
        });
        if (found == displays.cend() || seen.contains(configuration.id))
            return fail(error, tr("Unknown or duplicate display."));
        seen.insert(configuration.id);
        if (!configuration.mode.isValid() || !found->modes.contains(configuration.mode))
            return fail(error, tr("The selected resolution and refresh rate are unavailable on %1.").arg(configuration.id));
        if (configuration.dpi < 96 || configuration.dpi > 384)
            return fail(error, tr("UI DPI must be between 96 and 384."));
        if (qAbs(qint64(configuration.position.x())) > 32768 || qAbs(qint64(configuration.position.y())) > 32768)
            return fail(error, tr("Display positions must be between −32768 and 32768."));
        if (!configuration.enabled) {
            if (configuration.primary)
                return fail(error, tr("The primary display must be enabled."));
            continue;
        }
        ++enabled;
        primary += configuration.primary;
        for (const auto &other : configurations) {
            if (other.enabled && other.id != configuration.id && configuration.geometry().intersects(other.geometry()))
                return fail(error, tr("Displays overlap. Place them beside or above each other."));
        }
    }
    if (enabled == 0)
        return fail(error, tr("Keep at least one display enabled."));
    if (primary != 1)
        return fail(error, tr("Choose one enabled display as primary."));
    return true;
}

bool DisplayManager::apply(const Configurations &configurations, QString *error)
{
    if (!validate(m_displays, configurations, error))
        return false;
    if (!m_apply)
        return fail(error, tr("This backend cannot configure displays."));
    const Configurations previous = this->configurations();
    if (!m_apply(configurations, error)) {
        // Backends can fail part way through a group of modesets.
        QString recovery;
        if (!m_apply(previous, &recovery)) {
            emit recoveryFailed(tr("Could not restore the display configuration: %1").arg(recovery));
        } else {
            // A failed modeset may have blanked a CRTC before being rejected.
            // Republish the restored state and schedule a fresh desktop frame.
            emit changed();
        }
        return false;
    }
    for (Display &display : m_displays) {
        for (const auto &configuration : configurations) {
            if (display.configuration.id == configuration.id)
                display.configuration = configuration;
        }
    }
    emit changed();
    return true;
}

bool DisplayManager::preview(const Configurations &configurations, QString *error, int timeoutMs)
{
    if (previewPending())
        return fail(error, tr("Keep or revert the current changes first."));
    const Configurations previous = this->configurations();
    if (!apply(configurations, error))
        return false;
    m_previous = previous;
    m_timer.start(qMax(1, timeoutMs));
    emit previewChanged();
    return true;
}

bool DisplayManager::confirm(QString *error)
{
    if (!previewPending())
        return true;
    QSettings settings(settingsFile(), QSettings::IniFormat);
    settings.beginWriteArray(QStringLiteral("Displays"), m_displays.size());
    int index = 0;
    for (const Display &display : m_displays) {
        const auto &c = display.configuration;
        settings.setArrayIndex(index++);
        settings.setValue(QStringLiteral("id"), c.id);
        settings.setValue(QStringLiteral("size"), c.mode.size());
        settings.setValue(QStringLiteral("refresh"), c.mode.refreshRate());
        settings.setValue(QStringLiteral("position"), c.position);
        settings.setValue(QStringLiteral("dpi"), c.dpi);
        settings.setValue(QStringLiteral("enabled"), c.enabled);
        settings.setValue(QStringLiteral("primary"), c.primary);
    }
    settings.endArray();
    settings.sync();
    if (settings.status() != QSettings::NoError)
        return fail(error, tr("Could not save display settings. Changes will be reverted."));
    m_timer.stop();
    m_previous.clear();
    emit previewChanged();
    return true;
}

bool DisplayManager::revert(QString *error)
{
    if (m_previous.isEmpty())
        return true;
    m_timer.stop();
    const Configurations previous = m_previous;
    const bool restored = apply(previous, error);
    if (restored)
        m_previous.clear();
    else
        m_timer.start(1000);
    emit previewChanged();
    return restored;
}

bool DisplayManager::restoreSaved(QString *error)
{
    QSettings settings(settingsFile(), QSettings::IniFormat);
    Configurations saved;
    const int count = settings.beginReadArray(QStringLiteral("Displays"));
    for (int i = 0; i < count; ++i) {
        settings.setArrayIndex(i);
        saved.append({settings.value(QStringLiteral("id")).toString(),
                      QWaylandOutputMode(settings.value(QStringLiteral("size")).toSize(),
                                         settings.value(QStringLiteral("refresh")).toInt()),
                      settings.value(QStringLiteral("position")).toPoint(),
                      settings.value(QStringLiteral("dpi"), 96).toInt(),
                      settings.value(QStringLiteral("enabled"), true).toBool(),
                      settings.value(QStringLiteral("primary"), false).toBool()});
    }
    settings.endArray();
    if (saved.isEmpty())
        return true;
    // Only restore an exact connector set; an unplug/replug must leave a usable desktop.
    return apply(saved, error);
}

int DisplayManager::secondsRemaining() const
{
    return qMax(0, (m_timer.remainingTime() + 999) / 1000);
}

QRect DisplayManager::desktopGeometry() const
{
    QRect result;
    for (const auto &c : configurations()) {
        if (c.enabled)
            result |= c.geometry();
    }
    return result;
}

QRect DisplayManager::primaryGeometry() const
{
    for (const auto &c : configurations()) {
        if (c.enabled && c.primary)
            return c.geometry();
    }
    return {};
}

QRect DisplayManager::geometryAt(const QPoint &point) const
{
    const QPoint constrained = constrainPointer(point);
    for (const auto &c : configurations()) {
        if (c.enabled && c.geometry().contains(constrained))
            return c.geometry();
    }
    return primaryGeometry();
}

QPoint DisplayManager::constrainPointer(const QPoint &point) const
{
    QPoint closest = primaryGeometry().center();
    qint64 distance = std::numeric_limits<qint64>::max();
    for (const auto &c : configurations()) {
        if (!c.enabled)
            continue;
        const QRect rect = c.geometry();
        const QPoint candidate(qBound(rect.left(), point.x(), rect.right()), qBound(rect.top(), point.y(), rect.bottom()));
        const QPoint delta = candidate - point;
        const qint64 d = qint64(delta.x()) * delta.x() + qint64(delta.y()) * delta.y();
        if (d < distance) {
            closest = candidate;
            distance = d;
        }
    }
    return closest;
}

} // namespace bqs::platform
