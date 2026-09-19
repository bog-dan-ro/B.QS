#include "shell/statusnotifier/StatusNotifierManager.hpp"

#include "shell/statusnotifier/StatusNotifierHost.hpp"
#include "shell/statusnotifier/StatusNotifierItemProxy.hpp"
#include "shell/statusnotifier/StatusNotifierWatcher.hpp"

namespace bqs::shell {

StatusNotifierManager::StatusNotifierManager(QObject *parent) : QObject(parent)
{
    m_watcher = new StatusNotifierWatcher(this);
    connect(m_watcher, &StatusNotifierWatcher::itemRegistered, this, &StatusNotifierManager::addItem);
    connect(m_watcher, &StatusNotifierWatcher::itemUnregistered, this, &StatusNotifierManager::removeItem);
    m_host = new StatusNotifierHost(this);
    for (const StatusNotifierAddress &address : m_watcher->addresses())
        addItem(address);
}

StatusNotifierWatcher *StatusNotifierManager::watcher() const
{
    return m_watcher;
}

QList<StatusNotifierItemProxy *> StatusNotifierManager::items() const
{
    return m_items.values();
}

void StatusNotifierManager::addItem(const StatusNotifierAddress &address)
{
    const QString key = address.id();
    if (m_items.contains(key))
        return;
    auto *item = new StatusNotifierItemProxy(address, this);
    connect(item, &StatusNotifierItemProxy::unreachable, this, [this, address] { m_watcher->removeItem(address); });
    m_items.insert(key, item);
    emit itemAdded(item);
}

void StatusNotifierManager::removeItem(const StatusNotifierAddress &address)
{
    StatusNotifierItemProxy *item = m_items.take(address.id());
    if (!item)
        return;
    emit itemRemoved(item);
    item->deleteLater();
}

} // namespace bqs::shell
