#include "shell/statusnotifier/StatusNotifierHost.hpp"

#include <QCoreApplication>
#include <QDBusInterface>
#include <QDebug>

namespace bqs::shell {

StatusNotifierHost::StatusNotifierHost(QObject *parent)
    : QObject(parent),
      m_bus(QDBusConnection::sessionBus()),
      m_serviceName(QStringLiteral("org.kde.StatusNotifierHost-%1-1").arg(QCoreApplication::applicationPid()))
{
    if (!m_bus.isConnected() || !m_bus.registerService(m_serviceName)) {
        qWarning() << "B.QS could not register its StatusNotifierHost service";
        return;
    }
    m_available = true;
    QDBusInterface watcher(QStringLiteral("org.kde.StatusNotifierWatcher"), QStringLiteral("/StatusNotifierWatcher"),
                           QStringLiteral("org.kde.StatusNotifierWatcher"), m_bus);
    watcher.asyncCall(QStringLiteral("RegisterStatusNotifierHost"), m_serviceName);
}

StatusNotifierHost::~StatusNotifierHost()
{
    if (m_available)
        m_bus.unregisterService(m_serviceName);
}

QString StatusNotifierHost::serviceName() const
{
    return m_serviceName;
}

bool StatusNotifierHost::isAvailable() const
{
    return m_available;
}

} // namespace bqs::shell
