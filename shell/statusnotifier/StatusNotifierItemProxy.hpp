#pragma once

#include "shell/statusnotifier/StatusNotifierTypes.hpp"

#include <QDBusInterface>
#include <QIcon>
#include <QObject>

namespace bqs::shell {

class DBusMenuModel;

class StatusNotifierItemProxy final : public QObject
{
    Q_OBJECT

public:
    explicit StatusNotifierItemProxy(const StatusNotifierAddress &address, QObject *parent = nullptr);

    StatusNotifierAddress address() const;
    QString id() const;
    QString title() const;
    QString status() const;
    QString category() const;
    qint64 processId() const;

    QIcon icon() const;
    QIcon attentionIcon() const;
    QIcon overlayIcon() const;
    QIcon toolTipIcon() const;

    QString toolTipTitle() const;
    QString toolTipSubTitle() const;

    bool itemIsMenu() const;
    QDBusObjectPath menuPath() const;
    DBusMenuModel *menuModel();

    void activate(const QPoint &globalPosition);
    void secondaryActivate(const QPoint &globalPosition);
    void contextMenu(const QPoint &globalPosition);
    void scroll(int delta, Qt::Orientation orientation);
    void provideActivationToken(const QString &token);

Q_SIGNALS:
    void changed();
    void readyChanged(bool ready);
    void unreachable();

private Q_SLOTS:
    void refresh();
    void onNewStatus(const QString &status);
    void onPropertiesChanged(const QString &interface, const QVariantMap &changedProperties,
                             const QStringList &invalidated);

private:
    void applyProperties(const QVariantMap &properties);
    static QIcon iconFromProperties(const QString &name, const StatusNotifierPixmapList &pixmaps,
                                    const QString &themePath);

    StatusNotifierAddress m_address;
    QDBusInterface m_interface;
    QString m_id;
    QString m_title;
    QString m_status;
    QString m_category;
    qint64 m_processId = 0;
    QString m_iconName;
    QString m_attentionIconName;
    QString m_overlayIconName;
    QString m_iconThemePath;
    StatusNotifierPixmapList m_iconPixmaps;
    StatusNotifierPixmapList m_attentionIconPixmaps;
    StatusNotifierPixmapList m_overlayIconPixmaps;
    StatusNotifierToolTip m_toolTip;
    QDBusObjectPath m_menuPath;
    bool m_itemIsMenu = false;
    bool m_ready = false;
    DBusMenuModel *m_menuModel = nullptr;
};

} // namespace bqs::shell
