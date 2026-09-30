#include "shell/notifications/NotificationService.hpp"

#include <QDBusConnection>
#include <QDateTime>
#include <QDebug>
#include <QSettings>

namespace bqs::notifications {

namespace {

constexpr char kSettingsGroup[] = "Notifications";
constexpr char kSettingsDndKey[] = "Notifications/DoNotDisturb";

} // namespace

NotificationService::NotificationService(QObject *parent)
    : QObject(parent)
{
    loadSettings();
    registerDBus();
}

NotificationService::~NotificationService()
{
    unregisterDBus();
}

NotificationService *NotificationService::instance()
{
    static NotificationService s_instance;
    return &s_instance;
}

void NotificationService::setSettings(QSettings *settings)
{
    m_customSettings = settings;
    loadSettings();
}

void NotificationService::loadSettings()
{
    if (m_customSettings) {
        m_doNotDisturb = m_customSettings->value(QLatin1String(kSettingsDndKey), false).toBool();
    } else if (qEnvironmentVariableIsSet("BQS_SETTINGS_FILE")) {
        QSettings settings(qEnvironmentVariable("BQS_SETTINGS_FILE"), QSettings::IniFormat);
        m_doNotDisturb = settings.value(QLatin1String(kSettingsDndKey), false).toBool();
    } else {
        QSettings settings(QStringLiteral("BQS"), QStringLiteral("B.QS"));
        m_doNotDisturb = settings.value(QLatin1String(kSettingsDndKey), false).toBool();
    }
}

void NotificationService::saveSettings()
{
    if (m_customSettings) {
        m_customSettings->setValue(QLatin1String(kSettingsDndKey), m_doNotDisturb);
        m_customSettings->sync();
    } else if (qEnvironmentVariableIsSet("BQS_SETTINGS_FILE")) {
        QSettings settings(qEnvironmentVariable("BQS_SETTINGS_FILE"), QSettings::IniFormat);
        settings.setValue(QLatin1String(kSettingsDndKey), m_doNotDisturb);
        settings.sync();
    } else {
        QSettings settings(QStringLiteral("BQS"), QStringLiteral("B.QS"));
        settings.setValue(QLatin1String(kSettingsDndKey), m_doNotDisturb);
        settings.sync();
    }
}

void NotificationService::setDoNotDisturb(bool enabled)
{
    if (m_doNotDisturb == enabled)
        return;

    m_doNotDisturb = enabled;
    saveSettings();
    emit doNotDisturbChanged(enabled);
}

void NotificationService::registerDBus()
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;

    const bool serviceOk = bus.registerService(QStringLiteral("org.freedesktop.Notifications"));
    const bool objectOk = bus.registerObject(QStringLiteral("/org/freedesktop/Notifications"),
                                            QStringLiteral("org.freedesktop.Notifications"),
                                            this,
                                            QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals);
    m_dbusRegistered = serviceOk && objectOk;
}

void NotificationService::unregisterDBus()
{
    if (!m_dbusRegistered)
        return;

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        bus.unregisterObject(QStringLiteral("/org/freedesktop/Notifications"));
        bus.unregisterService(QStringLiteral("org.freedesktop.Notifications"));
    }
    m_dbusRegistered = false;
}

int NotificationService::unreadCount() const
{
    int count = 0;
    for (const auto &notif : m_notifications) {
        if (!notif.isRead)
            ++count;
    }
    return count;
}

DesktopNotification NotificationService::notification(uint32_t id) const
{
    for (const auto &notif : m_notifications) {
        if (notif.id == id)
            return notif;
    }
    return DesktopNotification();
}

uint32_t NotificationService::postNotification(const DesktopNotification &notification)
{
    DesktopNotification notif = notification;
    notif.timestamp = QDateTime::currentDateTime();

    // Check if replacing existing notification
    if (notif.replacesId > 0) {
        for (int i = 0; i < m_notifications.size(); ++i) {
            if (m_notifications[i].id == notif.replacesId) {
                notif.id = notif.replacesId;
                m_notifications[i] = notif;
                emit notificationUpdated(notif);
                emit unreadCountChanged(unreadCount());
                return notif.id;
            }
        }
    }

    notif.id = m_nextId++;
    m_notifications.append(notif);

    emit notificationAdded(notif);
    emit unreadCountChanged(unreadCount());
    return notif.id;
}

void NotificationService::closeNotification(uint32_t id, uint32_t reason)
{
    for (int i = 0; i < m_notifications.size(); ++i) {
        if (m_notifications[i].id == id) {
            m_notifications.removeAt(i);
            emit notificationClosed(id, reason);
            emit NotificationClosed(id, reason);
            emit unreadCountChanged(unreadCount());
            return;
        }
    }
}

void NotificationService::invokeAction(uint32_t id, const QString &actionKey)
{
    DesktopNotification notif = notification(id);
    if (notif.id == 0)
        return;

    emit actionInvoked(id, actionKey);
    emit ActionInvoked(id, actionKey);

    const bool isResident = notif.hints.value(QStringLiteral("resident"), false).toBool();
    if (!isResident)
        closeNotification(id, CloseReason::DismissedByUser);
}

void NotificationService::clearAll()
{
    if (m_notifications.isEmpty())
        return;

    const auto copy = m_notifications;
    m_notifications.clear();

    for (const auto &notif : copy) {
        emit notificationClosed(notif.id, CloseReason::DismissedByUser);
        emit NotificationClosed(notif.id, CloseReason::DismissedByUser);
    }

    emit notificationsCleared();
    emit unreadCountChanged(0);
}

void NotificationService::markAllRead()
{
    bool changed = false;
    for (auto &notif : m_notifications) {
        if (!notif.isRead) {
            notif.isRead = true;
            changed = true;
        }
    }
    if (changed)
        emit unreadCountChanged(0);
}

// org.freedesktop.Notifications slots
uint NotificationService::Notify(const QString &app_name, uint replaces_id,
                                const QString &app_icon, const QString &summary,
                                const QString &body, const QStringList &actions,
                                const QVariantMap &hints, int expire_timeout)
{
    DesktopNotification notif;
    notif.appName = app_name;
    notif.replacesId = replaces_id;
    notif.appIcon = app_icon;
    notif.summary = summary;
    notif.body = body;
    notif.hints = hints;
    notif.expireTimeout = expire_timeout;

    for (int i = 0; i + 1 < actions.size(); i += 2) {
        notif.actions.append({ actions.at(i), actions.at(i + 1) });
    }

    return postNotification(notif);
}

void NotificationService::CloseNotification(uint id)
{
    closeNotification(id, CloseReason::ClosedByCall);
}

QStringList NotificationService::GetCapabilities()
{
    return QStringList{
        QStringLiteral("body"),
        QStringLiteral("body-hyperlinks"),
        QStringLiteral("body-markup"),
        QStringLiteral("actions"),
        QStringLiteral("action-icons"),
        QStringLiteral("persistence")
    };
}

void NotificationService::GetServerInformation(QString &name, QString &vendor,
                                              QString &version, QString &spec_version)
{
    name = QStringLiteral("B.QS Notification Server");
    vendor = QStringLiteral("B.QS");
    version = QStringLiteral("1.0");
    spec_version = QStringLiteral("1.2");
}

} // namespace bqs::notifications
