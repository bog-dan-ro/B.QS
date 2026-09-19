#include "shell/statusnotifier/DBusMenuModel.hpp"

#include <QDBusConnection>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QDateTime>

namespace bqs::shell {
namespace {

constexpr auto kDBusMenuInterface = "com.canonical.dbusmenu";

QString plainLabel(QString label)
{
    label.remove(QLatin1Char('_'));
    return label;
}

} // namespace

DBusMenuModel::DBusMenuModel(const QString &service, const QDBusObjectPath &path, QObject *parent)
    : QObject(parent),
      m_service(service),
      m_path(path),
      m_interface(service, path.path(), QString::fromLatin1(kDBusMenuInterface), QDBusConnection::sessionBus())
{
    registerStatusNotifierTypes();
    QDBusConnection bus = QDBusConnection::sessionBus();
    bus.connect(service, path.path(), QString::fromLatin1(kDBusMenuInterface), QStringLiteral("LayoutUpdated"), this,
                SLOT(onLayoutUpdated(uint, int)));
    bus.connect(service, path.path(), QString::fromLatin1(kDBusMenuInterface), QStringLiteral("ItemsPropertiesUpdated"),
                this,
                SLOT(onItemsPropertiesUpdated(bqs::shell::DBusMenuItemPropertiesList,
                                              bqs::shell::DBusMenuRemovedPropertiesList)));
    refresh();
}

const DBusMenuLayout &DBusMenuModel::layout() const
{
    return m_layout;
}

QList<DBusMenuModel::Action> DBusMenuModel::actions() const
{
    QList<Action> result;
    appendActions(m_layout, 0, &result);
    return result;
}

bool DBusMenuModel::isValid() const
{
    return m_interface.isValid();
}

void DBusMenuModel::refresh()
{
    if (!m_interface.isValid() || m_refreshPending)
        return;
    m_refreshPending = true;
    auto *watcher =
            new QDBusPendingCallWatcher(m_interface.asyncCall(QStringLiteral("GetLayout"), 0, -1, QStringList()), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        m_refreshPending = false;
        const QDBusPendingReply<uint, DBusMenuLayout> reply = *watcher;
        watcher->deleteLater();
        if (reply.isError())
            return;
        m_revision = reply.argumentAt<0>();
        m_layout = reply.argumentAt<1>();
        emit layoutChanged();
    });
}

void DBusMenuModel::aboutToShow(int id)
{
    if (!m_interface.isValid())
        return;
    auto *watcher = new QDBusPendingCallWatcher(m_interface.asyncCall(QStringLiteral("AboutToShow"), id), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        refresh();
    });
}

void DBusMenuModel::trigger(int id, uint timestamp)
{
    if (!m_interface.isValid())
        return;
    if (!timestamp)
        timestamp = uint(QDateTime::currentMSecsSinceEpoch() & 0xffffffff);
    m_interface.asyncCall(QStringLiteral("Event"), id, QStringLiteral("clicked"),
                          QVariant::fromValue(QDBusVariant(QString())), timestamp);
}

void DBusMenuModel::onLayoutUpdated(uint revision, int parentId)
{
    Q_UNUSED(parentId);
    if (revision >= m_revision)
        refresh();
}

void DBusMenuModel::onItemsPropertiesUpdated(const DBusMenuItemPropertiesList &updated,
                                             const DBusMenuRemovedPropertiesList &removed)
{
    Q_UNUSED(updated);
    Q_UNUSED(removed);
    refresh();
}

void DBusMenuModel::appendActions(const DBusMenuLayout &parent, int depth, QList<Action> *actions)
{
    for (const DBusMenuLayout &item : parent.children) {
        if (!item.properties.value(QStringLiteral("visible"), true).toBool())
            continue;
        const QString type = item.properties.value(QStringLiteral("type")).toString();
        if (type == QLatin1String("separator")) {
            actions->append({ item.id, {}, {}, false, true, false, depth });
            continue;
        }

        const QString toggleType = item.properties.value(QStringLiteral("toggle-type")).toString();
        actions->append({ item.id, plainLabel(item.properties.value(QStringLiteral("label")).toString()),
                          item.properties.value(QStringLiteral("icon-name")).toString(),
                          item.properties.value(QStringLiteral("enabled"), true).toBool(), false,
                          !toggleType.isEmpty() && item.properties.value(QStringLiteral("toggle-state"), 0).toInt() > 0,
                          depth });
        appendActions(item, depth + 1, actions);
    }
}

} // namespace bqs::shell
