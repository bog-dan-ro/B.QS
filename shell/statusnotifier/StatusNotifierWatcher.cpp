#include "shell/statusnotifier/StatusNotifierWatcher.hpp"

#include <QDBusConnectionInterface>
#include <QDBusError>
#include <QDebug>

namespace bqs::shell {
namespace {

constexpr auto kWatcherService = "org.kde.StatusNotifierWatcher";
constexpr auto kWatcherPath = "/StatusNotifierWatcher";

} // namespace

StatusNotifierWatcher::StatusNotifierWatcher(QObject *parent)
    : QObject(parent), m_bus(QDBusConnection::sessionBus()), m_serviceWatcher(this)
{
    registerStatusNotifierTypes();
    m_serviceWatcher.setConnection(m_bus);
    m_serviceWatcher.setWatchMode(QDBusServiceWatcher::WatchForUnregistration);
    connect(&m_serviceWatcher, &QDBusServiceWatcher::serviceUnregistered, this,
            &StatusNotifierWatcher::serviceUnregistered);

    if (!m_bus.isConnected()) {
        qWarning() << "B.QS has no session D-Bus; status items are unavailable";
        return;
    }
    if (!m_bus.registerService(QString::fromLatin1(kWatcherService))) {
        qWarning().noquote() << "B.QS could not own" << kWatcherService << m_bus.lastError().message();
        return;
    }
    const auto options = QDBusConnection::ExportScriptableSlots | QDBusConnection::ExportScriptableSignals
            | QDBusConnection::ExportScriptableProperties;
    if (!m_bus.registerObject(QString::fromLatin1(kWatcherPath), this, options)) {
        qWarning().noquote() << "B.QS could not export StatusNotifierWatcher:" << m_bus.lastError().message();
        m_bus.unregisterService(QString::fromLatin1(kWatcherService));
        return;
    }
    m_available = true;
}

StatusNotifierWatcher::~StatusNotifierWatcher()
{
    if (m_available) {
        m_bus.unregisterObject(QString::fromLatin1(kWatcherPath));
        m_bus.unregisterService(QString::fromLatin1(kWatcherService));
    }
}

bool StatusNotifierWatcher::isAvailable() const
{
    return m_available;
}

QStringList StatusNotifierWatcher::registeredStatusNotifierItems() const
{
    QStringList result;
    result.reserve(m_items.size());
    for (const StatusNotifierAddress &address : m_items)
        result.append(address.id());
    return result;
}

bool StatusNotifierWatcher::isStatusNotifierHostRegistered() const
{
    return !m_hosts.isEmpty();
}

int StatusNotifierWatcher::protocolVersion() const
{
    return 0;
}

QList<StatusNotifierAddress> StatusNotifierWatcher::addresses() const
{
    return m_items;
}

void StatusNotifierWatcher::removeItem(const StatusNotifierAddress &address)
{
    if (!m_items.removeOne(address))
        return;
    emit StatusNotifierItemUnregistered(address.id());
    emit itemUnregistered(address);
}

void StatusNotifierWatcher::RegisterStatusNotifierItem(const QString &serviceOrPath)
{
    const StatusNotifierAddress address = normalizeItem(serviceOrPath);
    if (!address.isValid() || !serviceExists(address.service) || m_items.contains(address))
        return;

    m_items.append(address);
    m_serviceWatcher.addWatchedService(address.service);
    emit StatusNotifierItemRegistered(address.id());
    emit itemRegistered(address);
}

void StatusNotifierWatcher::RegisterStatusNotifierHost(const QString &service)
{
    const QString host = service.isEmpty() && calledFromDBus() ? message().service() : service;
    if (host.isEmpty() || !serviceExists(host) || m_hosts.contains(host))
        return;
    const bool hadHost = !m_hosts.isEmpty();
    m_hosts.append(host);
    m_serviceWatcher.addWatchedService(host);
    if (!hadHost)
        emit StatusNotifierHostRegistered();
}

void StatusNotifierWatcher::serviceUnregistered(const QString &service)
{
    for (qsizetype index = m_items.size() - 1; index >= 0; --index) {
        if (m_items.at(index).service != service)
            continue;
        const StatusNotifierAddress address = m_items.at(index);
        removeItem(address);
    }

    const bool hadHost = !m_hosts.isEmpty();
    m_hosts.removeAll(service);
    if (hadHost && m_hosts.isEmpty())
        emit StatusNotifierHostUnregistered();
}

StatusNotifierAddress StatusNotifierWatcher::normalizeItem(const QString &serviceOrPath) const
{
    if (serviceOrPath.startsWith(QLatin1Char('/'))) {
        const QString sender = calledFromDBus() ? message().service() : QString();
        return { sender, QDBusObjectPath(serviceOrPath) };
    }
    return { serviceOrPath, QDBusObjectPath(QStringLiteral("/StatusNotifierItem")) };
}

bool StatusNotifierWatcher::serviceExists(const QString &service) const
{
    if (!m_bus.interface())
        return false;
    const QDBusReply<bool> reply = m_bus.interface()->isServiceRegistered(service);
    return reply.isValid() && reply.value();
}

} // namespace bqs::shell
