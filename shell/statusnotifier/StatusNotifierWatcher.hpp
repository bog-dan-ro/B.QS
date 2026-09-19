#pragma once

#include "shell/statusnotifier/StatusNotifierTypes.hpp"

#include <QDBusContext>
#include <QDBusConnection>
#include <QDBusServiceWatcher>
#include <QObject>

namespace bqs::shell {

class StatusNotifierWatcher final : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.StatusNotifierWatcher")
    Q_PROPERTY(QStringList RegisteredStatusNotifierItems READ registeredStatusNotifierItems)
    Q_PROPERTY(bool IsStatusNotifierHostRegistered READ isStatusNotifierHostRegistered)
    Q_PROPERTY(int ProtocolVersion READ protocolVersion CONSTANT)

public:
    explicit StatusNotifierWatcher(QObject *parent = nullptr);
    ~StatusNotifierWatcher() override;

    bool isAvailable() const;
    QStringList registeredStatusNotifierItems() const;
    bool isStatusNotifierHostRegistered() const;
    int protocolVersion() const;
    QList<StatusNotifierAddress> addresses() const;
    void removeItem(const StatusNotifierAddress &address);

public Q_SLOTS:
    Q_SCRIPTABLE void RegisterStatusNotifierItem(const QString &serviceOrPath);
    Q_SCRIPTABLE void RegisterStatusNotifierHost(const QString &service);

Q_SIGNALS:
    Q_SCRIPTABLE void StatusNotifierItemRegistered(const QString &id);
    Q_SCRIPTABLE void StatusNotifierItemUnregistered(const QString &id);
    Q_SCRIPTABLE void StatusNotifierHostRegistered();
    Q_SCRIPTABLE void StatusNotifierHostUnregistered();

    void itemRegistered(const bqs::shell::StatusNotifierAddress &address);
    void itemUnregistered(const bqs::shell::StatusNotifierAddress &address);

private Q_SLOTS:
    void serviceUnregistered(const QString &service);

private:
    StatusNotifierAddress normalizeItem(const QString &serviceOrPath) const;
    bool serviceExists(const QString &service) const;

    QDBusConnection m_bus;
    QDBusServiceWatcher m_serviceWatcher;
    QList<StatusNotifierAddress> m_items;
    QStringList m_hosts;
    bool m_available = false;
};

} // namespace bqs::shell
