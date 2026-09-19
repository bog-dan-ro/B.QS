#pragma once

#include "shell/statusnotifier/StatusNotifierItemProxy.hpp"
#include "shell/statusnotifier/StatusNotifierTypes.hpp"

#include <QHash>
#include <QObject>

namespace bqs::shell {

class StatusNotifierHost;
class StatusNotifierWatcher;

class StatusNotifierManager final : public QObject
{
    Q_OBJECT

public:
    explicit StatusNotifierManager(QObject *parent = nullptr);

    StatusNotifierWatcher *watcher() const;
    QList<StatusNotifierItemProxy *> items() const;

Q_SIGNALS:
    void itemAdded(bqs::shell::StatusNotifierItemProxy *item);
    void itemRemoved(bqs::shell::StatusNotifierItemProxy *item);

private Q_SLOTS:
    void addItem(const bqs::shell::StatusNotifierAddress &address);
    void removeItem(const bqs::shell::StatusNotifierAddress &address);

private:
    StatusNotifierWatcher *m_watcher = nullptr;
    StatusNotifierHost *m_host = nullptr;
    QHash<QString, StatusNotifierItemProxy *> m_items;
};

} // namespace bqs::shell
