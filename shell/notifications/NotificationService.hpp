#pragma once

#include "shell/notifications/NotificationTypes.hpp"

#include <QDBusContext>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSettings>

namespace bqs::notifications {

class NotificationService : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Notifications")

public:
    explicit NotificationService(QObject *parent = nullptr);
    ~NotificationService() override;

    static NotificationService *instance();

    bool doNotDisturb() const { return m_doNotDisturb; }
    void setDoNotDisturb(bool enabled);

    void setSettings(QSettings *settings);
    QSettings *settings() const { return m_customSettings; }

    QList<DesktopNotification> notifications() const { return m_notifications; }
    DesktopNotification notification(uint32_t id) const;
    int count() const { return m_notifications.size(); }
    int unreadCount() const;

    uint32_t postNotification(const DesktopNotification &notification);
    void closeNotification(uint32_t id, uint32_t reason = CloseReason::DismissedByUser);
    void invokeAction(uint32_t id, const QString &actionKey);
    void clearAll();
    void markAllRead();

public Q_SLOTS:
    // org.freedesktop.Notifications methods
    Q_SCRIPTABLE uint Notify(const QString &app_name, uint replaces_id,
                            const QString &app_icon, const QString &summary,
                            const QString &body, const QStringList &actions,
                            const QVariantMap &hints, int expire_timeout);

    Q_SCRIPTABLE void CloseNotification(uint id);

    Q_SCRIPTABLE QStringList GetCapabilities();

    Q_SCRIPTABLE void GetServerInformation(QString &name, QString &vendor,
                                           QString &version, QString &spec_version);

Q_SIGNALS:
    // org.freedesktop.Notifications signals
    Q_SCRIPTABLE void NotificationClosed(uint id, uint reason);
    Q_SCRIPTABLE void ActionInvoked(uint id, const QString &action_key);

    // C++ signals
    void notificationAdded(const bqs::notifications::DesktopNotification &notification);
    void notificationUpdated(const bqs::notifications::DesktopNotification &notification);
    void notificationClosed(uint32_t id, uint32_t reason);
    void actionInvoked(uint32_t id, const QString &actionKey);
    void doNotDisturbChanged(bool enabled);
    void notificationsCleared();
    void unreadCountChanged(int count);

private:
    void registerDBus();
    void unregisterDBus();
    void loadSettings();
    void saveSettings();

    QList<DesktopNotification> m_notifications;
    uint32_t m_nextId = 1;
    bool m_doNotDisturb = false;
    bool m_dbusRegistered = false;
    QPointer<QSettings> m_customSettings;
};

} // namespace bqs::notifications
