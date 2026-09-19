#include "shell/statusnotifier/StatusNotifierTypes.hpp"

#include <QDBusMetaType>
#include <QDBusVariant>

#include <limits>

namespace bqs::shell {

QString StatusNotifierAddress::id() const
{
    return service + path.path();
}

bool StatusNotifierAddress::isValid() const
{
    return !service.isEmpty() && !path.path().isEmpty() && path.path().startsWith(QLatin1Char('/'));
}

QDBusArgument &operator<<(QDBusArgument &argument, const StatusNotifierPixmap &pixmap)
{
    argument.beginStructure();
    argument << pixmap.width << pixmap.height << pixmap.data;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, StatusNotifierPixmap &pixmap)
{
    argument.beginStructure();
    argument >> pixmap.width >> pixmap.height >> pixmap.data;
    argument.endStructure();
    return argument;
}

QDBusArgument &operator<<(QDBusArgument &argument, const StatusNotifierToolTip &toolTip)
{
    argument.beginStructure();
    argument << toolTip.iconName << toolTip.iconPixmaps << toolTip.title << toolTip.subTitle;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, StatusNotifierToolTip &toolTip)
{
    argument.beginStructure();
    argument >> toolTip.iconName >> toolTip.iconPixmaps >> toolTip.title >> toolTip.subTitle;
    argument.endStructure();
    return argument;
}

QDBusArgument &operator<<(QDBusArgument &argument, const DBusMenuLayout &layout)
{
    argument.beginStructure();
    argument << layout.id << layout.properties;
    argument.beginArray(qMetaTypeId<QDBusVariant>());
    for (const DBusMenuLayout &child : layout.children)
        argument << QDBusVariant(QVariant::fromValue(child));
    argument.endArray();
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, DBusMenuLayout &layout)
{
    argument.beginStructure();
    argument >> layout.id >> layout.properties;
    argument.beginArray();
    layout.children.clear();
    while (!argument.atEnd()) {
        QDBusVariant childVariant;
        argument >> childVariant;
        const QVariant value = childVariant.variant();
        if (value.metaType() == QMetaType::fromType<QDBusArgument>())
            layout.children.append(qdbus_cast<DBusMenuLayout>(value.value<QDBusArgument>()));
        else if (value.canConvert<DBusMenuLayout>())
            layout.children.append(value.value<DBusMenuLayout>());
    }
    argument.endArray();
    argument.endStructure();
    return argument;
}

QDBusArgument &operator<<(QDBusArgument &argument, const DBusMenuItemProperties &properties)
{
    argument.beginStructure();
    argument << properties.id << properties.properties;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, DBusMenuItemProperties &properties)
{
    argument.beginStructure();
    argument >> properties.id >> properties.properties;
    argument.endStructure();
    return argument;
}

QDBusArgument &operator<<(QDBusArgument &argument, const DBusMenuRemovedProperties &properties)
{
    argument.beginStructure();
    argument << properties.id << properties.properties;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, DBusMenuRemovedProperties &properties)
{
    argument.beginStructure();
    argument >> properties.id >> properties.properties;
    argument.endStructure();
    return argument;
}

void registerStatusNotifierTypes()
{
    static const bool registered = [] {
        qRegisterMetaType<StatusNotifierAddress>();
        qDBusRegisterMetaType<StatusNotifierPixmap>();
        qDBusRegisterMetaType<StatusNotifierPixmapList>();
        qDBusRegisterMetaType<StatusNotifierToolTip>();
        qDBusRegisterMetaType<DBusMenuLayout>();
        qDBusRegisterMetaType<DBusMenuItemProperties>();
        qDBusRegisterMetaType<DBusMenuItemPropertiesList>();
        qDBusRegisterMetaType<DBusMenuRemovedProperties>();
        qDBusRegisterMetaType<DBusMenuRemovedPropertiesList>();
        return true;
    }();
    Q_UNUSED(registered);
}

QImage statusNotifierImage(const StatusNotifierPixmap &pixmap)
{
    if (pixmap.width <= 0 || pixmap.height <= 0
        || qsizetype(pixmap.width) * pixmap.height > std::numeric_limits<int>::max() / 4
        || pixmap.data.size() != qsizetype(pixmap.width) * pixmap.height * 4) {
        return {};
    }

    QImage image(pixmap.width, pixmap.height, QImage::Format_ARGB32);
    const auto *source = reinterpret_cast<const uchar *>(pixmap.data.constData());
    for (int y = 0; y < pixmap.height; ++y) {
        auto *destination = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < pixmap.width; ++x) {
            const qsizetype offset = (qsizetype(y) * pixmap.width + x) * 4;
            const int alpha = source[offset];
            const int red = source[offset + 1];
            const int green = source[offset + 2];
            const int blue = source[offset + 3];
            destination[x] = qRgba(red, green, blue, alpha);
        }
    }
    return image;
}

QImage bestStatusNotifierImage(const StatusNotifierPixmapList &pixmaps, const QSize &requestedSize)
{
    const StatusNotifierPixmap *best = nullptr;
    qint64 bestDistance = std::numeric_limits<qint64>::max();
    for (const StatusNotifierPixmap &pixmap : pixmaps) {
        if (pixmap.width <= 0 || pixmap.height <= 0)
            continue;
        const qint64 distance =
                qAbs(pixmap.width - requestedSize.width()) + qAbs(pixmap.height - requestedSize.height());
        if (distance < bestDistance) {
            best = &pixmap;
            bestDistance = distance;
        }
    }
    return best ? statusNotifierImage(*best) : QImage();
}

} // namespace bqs::shell
