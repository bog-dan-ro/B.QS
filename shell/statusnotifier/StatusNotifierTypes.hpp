#pragma once

#include <QByteArray>
#include <QDBusArgument>
#include <QDBusObjectPath>
#include <QImage>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QVariantMap>

namespace bqs::shell {

struct StatusNotifierAddress
{
    QString service;
    QDBusObjectPath path;

    QString id() const;
    bool isValid() const;
    bool operator==(const StatusNotifierAddress &other) const = default;
};

struct StatusNotifierPixmap
{
    int width = 0;
    int height = 0;
    QByteArray data;

    bool operator==(const StatusNotifierPixmap &other) const = default;
};
using StatusNotifierPixmapList = QList<StatusNotifierPixmap>;

struct StatusNotifierToolTip
{
    QString iconName;
    StatusNotifierPixmapList iconPixmaps;
    QString title;
    QString subTitle;
};

struct DBusMenuLayout
{
    int id = 0;
    QVariantMap properties;
    QList<DBusMenuLayout> children;
};

struct DBusMenuItemProperties
{
    int id = 0;
    QVariantMap properties;
};
using DBusMenuItemPropertiesList = QList<DBusMenuItemProperties>;

struct DBusMenuRemovedProperties
{
    int id = 0;
    QStringList properties;
};
using DBusMenuRemovedPropertiesList = QList<DBusMenuRemovedProperties>;

QDBusArgument &operator<<(QDBusArgument &argument, const StatusNotifierPixmap &pixmap);
const QDBusArgument &operator>>(const QDBusArgument &argument, StatusNotifierPixmap &pixmap);
QDBusArgument &operator<<(QDBusArgument &argument, const StatusNotifierToolTip &toolTip);
const QDBusArgument &operator>>(const QDBusArgument &argument, StatusNotifierToolTip &toolTip);
QDBusArgument &operator<<(QDBusArgument &argument, const DBusMenuLayout &layout);
const QDBusArgument &operator>>(const QDBusArgument &argument, DBusMenuLayout &layout);
QDBusArgument &operator<<(QDBusArgument &argument, const DBusMenuItemProperties &properties);
const QDBusArgument &operator>>(const QDBusArgument &argument, DBusMenuItemProperties &properties);
QDBusArgument &operator<<(QDBusArgument &argument, const DBusMenuRemovedProperties &properties);
const QDBusArgument &operator>>(const QDBusArgument &argument, DBusMenuRemovedProperties &properties);

void registerStatusNotifierTypes();
QImage statusNotifierImage(const StatusNotifierPixmap &pixmap);
QImage bestStatusNotifierImage(const StatusNotifierPixmapList &pixmaps, const QSize &requestedSize);

} // namespace bqs::shell

Q_DECLARE_METATYPE(bqs::shell::StatusNotifierAddress)
Q_DECLARE_METATYPE(bqs::shell::StatusNotifierPixmap)
Q_DECLARE_METATYPE(bqs::shell::StatusNotifierPixmapList)
Q_DECLARE_METATYPE(bqs::shell::StatusNotifierToolTip)
Q_DECLARE_METATYPE(bqs::shell::DBusMenuLayout)
Q_DECLARE_METATYPE(bqs::shell::DBusMenuItemProperties)
Q_DECLARE_METATYPE(bqs::shell::DBusMenuItemPropertiesList)
Q_DECLARE_METATYPE(bqs::shell::DBusMenuRemovedProperties)
Q_DECLARE_METATYPE(bqs::shell::DBusMenuRemovedPropertiesList)
