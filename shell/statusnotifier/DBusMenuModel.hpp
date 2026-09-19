#pragma once

#include "shell/statusnotifier/StatusNotifierTypes.hpp"

#include <QDBusInterface>
#include <QObject>

namespace bqs::shell {

class DBusMenuModel final : public QObject
{
    Q_OBJECT

public:
    struct Action
    {
        int id = 0;
        QString label;
        QString iconName;
        bool enabled = true;
        bool separator = false;
        bool checked = false;
        int depth = 0;
    };

    DBusMenuModel(const QString &service, const QDBusObjectPath &path, QObject *parent = nullptr);

    const DBusMenuLayout &layout() const;
    QList<Action> actions() const;
    bool isValid() const;

    void refresh();
    void aboutToShow(int id = 0);
    void trigger(int id, uint timestamp = 0);

Q_SIGNALS:
    void layoutChanged();

private Q_SLOTS:
    void onLayoutUpdated(uint revision, int parentId);
    void onItemsPropertiesUpdated(const DBusMenuItemPropertiesList &updated,
                                  const DBusMenuRemovedPropertiesList &removed);

private:
    static void appendActions(const DBusMenuLayout &parent, int depth, QList<Action> *actions);

    QString m_service;
    QDBusObjectPath m_path;
    QDBusInterface m_interface;
    DBusMenuLayout m_layout;
    uint m_revision = 0;
    bool m_refreshPending = false;
};

} // namespace bqs::shell
