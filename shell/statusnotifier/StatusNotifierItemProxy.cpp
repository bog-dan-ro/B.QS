#include "shell/statusnotifier/StatusNotifierItemProxy.hpp"

#include "shell/statusnotifier/DBusMenuModel.hpp"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusReply>
#include <QDBusVariant>
#include <QDir>
#include <QFileInfo>
#include <QPainter>
#include <QRegularExpression>

namespace bqs::shell {
namespace {

constexpr auto kItemInterface = "org.kde.StatusNotifierItem";

template <typename T>
T dbusValue(const QVariant &value)
{
    QVariant unwrapped = value;
    if (unwrapped.metaType() == QMetaType::fromType<QDBusVariant>())
        unwrapped = unwrapped.value<QDBusVariant>().variant();
    if (unwrapped.canConvert<T>())
        return unwrapped.value<T>();
    if (unwrapped.metaType() == QMetaType::fromType<QDBusArgument>())
        return qdbus_cast<T>(unwrapped.value<QDBusArgument>());
    return {};
}

} // namespace

StatusNotifierItemProxy::StatusNotifierItemProxy(const StatusNotifierAddress &address, QObject *parent)
    : QObject(parent),
      m_address(address),
      m_interface(address.service, address.path.path(), QString::fromLatin1(kItemInterface),
                  QDBusConnection::sessionBus())
{
    registerStatusNotifierTypes();
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (QDBusConnectionInterface *interface = bus.interface()) {
        const QDBusReply<uint> processId = interface->servicePid(address.service);
        if (processId.isValid())
            m_processId = processId.value();
    }
    for (const QString &signal :
         { QStringLiteral("NewTitle"), QStringLiteral("NewIcon"), QStringLiteral("NewAttentionIcon"),
           QStringLiteral("NewOverlayIcon"), QStringLiteral("NewToolTip"), QStringLiteral("NewIconThemePath"),
           QStringLiteral("NewMenu") }) {
        bus.connect(address.service, address.path.path(), QString::fromLatin1(kItemInterface), signal, this,
                    SLOT(refresh()));
    }
    bus.connect(address.service, address.path.path(), QString::fromLatin1(kItemInterface), QStringLiteral("NewStatus"),
                this, SLOT(onNewStatus(QString)));
    bus.connect(address.service, address.path.path(), QStringLiteral("org.freedesktop.DBus.Properties"),
                QStringLiteral("PropertiesChanged"), this,
                SLOT(onPropertiesChanged(QString, QVariantMap, QStringList)));
    refresh();
}

StatusNotifierAddress StatusNotifierItemProxy::address() const
{
    return m_address;
}

QString StatusNotifierItemProxy::id() const
{
    return m_id.isEmpty() ? m_address.id() : m_id;
}

QString StatusNotifierItemProxy::title() const
{
    return m_title;
}

QString StatusNotifierItemProxy::status() const
{
    return m_status;
}

QString StatusNotifierItemProxy::category() const
{
    return m_category;
}

qint64 StatusNotifierItemProxy::processId() const
{
    return m_processId;
}

QIcon StatusNotifierItemProxy::icon() const
{
    return iconFromProperties(m_iconName, m_iconPixmaps, m_iconThemePath);
}

QIcon StatusNotifierItemProxy::attentionIcon() const
{
    return iconFromProperties(m_attentionIconName, m_attentionIconPixmaps, m_iconThemePath);
}

QIcon StatusNotifierItemProxy::overlayIcon() const
{
    return iconFromProperties(m_overlayIconName, m_overlayIconPixmaps, m_iconThemePath);
}

QIcon StatusNotifierItemProxy::toolTipIcon() const
{
    const QIcon icon = iconFromProperties(m_toolTip.iconName, m_toolTip.iconPixmaps, m_iconThemePath);
    return icon.isNull() ? this->icon() : icon;
}

QString StatusNotifierItemProxy::toolTipTitle() const
{
    return m_toolTip.title.isEmpty() ? m_title : m_toolTip.title;
}

QString StatusNotifierItemProxy::toolTipSubTitle() const
{
    QString text = m_toolTip.subTitle;
    text.remove(QRegularExpression(QStringLiteral("<[^>]*>")));
    return text;
}

bool StatusNotifierItemProxy::itemIsMenu() const
{
    return m_itemIsMenu;
}

QDBusObjectPath StatusNotifierItemProxy::menuPath() const
{
    return m_menuPath;
}

DBusMenuModel *StatusNotifierItemProxy::menuModel()
{
    if (m_menuPath.path().isEmpty() || m_menuPath.path() == QLatin1String("/"))
        return nullptr;
    if (!m_menuModel)
        m_menuModel = new DBusMenuModel(m_address.service, m_menuPath, this);
    return m_menuModel;
}

void StatusNotifierItemProxy::activate(const QPoint &globalPosition)
{
    m_interface.asyncCall(QStringLiteral("Activate"), globalPosition.x(), globalPosition.y());
}

void StatusNotifierItemProxy::secondaryActivate(const QPoint &globalPosition)
{
    m_interface.asyncCall(QStringLiteral("SecondaryActivate"), globalPosition.x(), globalPosition.y());
}

void StatusNotifierItemProxy::contextMenu(const QPoint &globalPosition)
{
    m_interface.asyncCall(QStringLiteral("ContextMenu"), globalPosition.x(), globalPosition.y());
}

void StatusNotifierItemProxy::scroll(int delta, Qt::Orientation orientation)
{
    m_interface.asyncCall(QStringLiteral("Scroll"), delta,
                          orientation == Qt::Horizontal ? QStringLiteral("horizontal") : QStringLiteral("vertical"));
}

void StatusNotifierItemProxy::provideActivationToken(const QString &token)
{
    m_interface.asyncCall(QStringLiteral("ProvideXdgActivationToken"), token);
}

void StatusNotifierItemProxy::refresh()
{
    QDBusInterface properties(m_address.service, m_address.path.path(),
                              QStringLiteral("org.freedesktop.DBus.Properties"), QDBusConnection::sessionBus());
    auto *watcher = new QDBusPendingCallWatcher(
            properties.asyncCall(QStringLiteral("GetAll"), QString::fromLatin1(kItemInterface)), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        const QDBusPendingReply<QVariantMap> reply = *watcher;
        watcher->deleteLater();
        if (reply.isError()) {
            if (!m_ready)
                emit unreachable();
            return;
        }
        applyProperties(reply.value());
        if (!m_ready) {
            m_ready = true;
            emit readyChanged(true);
        }
        emit changed();
    });
}

void StatusNotifierItemProxy::onNewStatus(const QString &status)
{
    if (m_status == status)
        return;
    m_status = status;
    emit changed();
}

void StatusNotifierItemProxy::onPropertiesChanged(const QString &interface, const QVariantMap &changedProperties,
                                                  const QStringList &invalidated)
{
    if (interface != QLatin1String(kItemInterface))
        return;
    applyProperties(changedProperties);
    if (!invalidated.isEmpty())
        refresh();
    else
        emit changed();
}

void StatusNotifierItemProxy::applyProperties(const QVariantMap &properties)
{
    const auto stringProperty = [&properties](const char *name, QString *destination) {
        const auto it = properties.constFind(QString::fromLatin1(name));
        if (it != properties.cend())
            *destination = it->toString();
    };
    stringProperty("Id", &m_id);
    stringProperty("Title", &m_title);
    stringProperty("Status", &m_status);
    stringProperty("Category", &m_category);
    stringProperty("IconName", &m_iconName);
    stringProperty("AttentionIconName", &m_attentionIconName);
    stringProperty("OverlayIconName", &m_overlayIconName);
    stringProperty("IconThemePath", &m_iconThemePath);

    if (properties.contains(QStringLiteral("IconPixmap")))
        m_iconPixmaps = dbusValue<StatusNotifierPixmapList>(properties.value(QStringLiteral("IconPixmap")));
    if (properties.contains(QStringLiteral("AttentionIconPixmap"))) {
        m_attentionIconPixmaps =
                dbusValue<StatusNotifierPixmapList>(properties.value(QStringLiteral("AttentionIconPixmap")));
    }
    if (properties.contains(QStringLiteral("OverlayIconPixmap"))) {
        m_overlayIconPixmaps =
                dbusValue<StatusNotifierPixmapList>(properties.value(QStringLiteral("OverlayIconPixmap")));
    }
    if (properties.contains(QStringLiteral("ToolTip")))
        m_toolTip = dbusValue<StatusNotifierToolTip>(properties.value(QStringLiteral("ToolTip")));
    if (properties.contains(QStringLiteral("ItemIsMenu")))
        m_itemIsMenu = properties.value(QStringLiteral("ItemIsMenu")).toBool();
    if (properties.contains(QStringLiteral("Menu"))) {
        const QDBusObjectPath menu = dbusValue<QDBusObjectPath>(properties.value(QStringLiteral("Menu")));
        if (menu.path() != m_menuPath.path()) {
            delete m_menuModel;
            m_menuModel = nullptr;
            m_menuPath = menu;
        }
    }
}

QIcon StatusNotifierItemProxy::iconFromProperties(const QString &name, const StatusNotifierPixmapList &pixmaps,
                                                  const QString &themePath)
{
    if (!name.isEmpty()) {
        if (QFileInfo(name).isAbsolute()) {
            QIcon icon(name);
            if (!icon.isNull())
                return icon;
        }
        QIcon icon = QIcon::fromTheme(name);
        if (!icon.isNull())
            return icon;
        if (!themePath.isEmpty()) {
            icon = QIcon(QDir(themePath).filePath(name));
            if (!icon.isNull())
                return icon;
        }
    }

    const QImage image = bestStatusNotifierImage(pixmaps, QSize(22, 22));
    return image.isNull() ? QIcon() : QIcon(QPixmap::fromImage(image));
}

} // namespace bqs::shell
