#pragma once

#include <QDateTime>
#include <QList>
#include <QString>
#include <QVariantMap>

namespace bqs::notifications {

enum CloseReason : uint32_t {
    Expired = 1,
    DismissedByUser = 2,
    ClosedByCall = 3,
    Undefined = 4
};

enum class Urgency : uint8_t {
    Low = 0,
    Normal = 1,
    Critical = 2
};

struct NotificationAction {
    QString key;
    QString text;
};

struct DesktopNotification {
    uint32_t id = 0;
    QString appName;
    uint32_t replacesId = 0;
    QString appIcon;
    QString summary;
    QString body;
    QList<NotificationAction> actions;
    QVariantMap hints;
    int32_t expireTimeout = -1;
    QDateTime timestamp;
    bool isRead = false;

    Urgency urgency() const {
        if (hints.contains(QStringLiteral("urgency"))) {
            const int u = hints.value(QStringLiteral("urgency")).toInt();
            if (u <= 0)
                return Urgency::Low;
            if (u >= 2)
                return Urgency::Critical;
            return Urgency::Normal;
        }
        return Urgency::Normal;
    }
};

} // namespace bqs::notifications
