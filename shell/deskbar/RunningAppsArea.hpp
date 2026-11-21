#pragma once

#include <QHash>
#include <QIcon>
#include <QList>
#include <QWidget>

class QBoxLayout;

namespace bqs::shell {

class RunningAppWidget;

class RunningAppsArea final : public QWidget
{
    Q_OBJECT

public:
    struct Application
    {
        QString id;
        QString name;
        QIcon icon;
        //! Zero for an application pinned to the Deskbar that is not running.
        int windowCount = 1;
        bool active = false;

        bool operator==(const Application &other) const = default;
    };

    explicit RunningAppsArea(QWidget *parent = nullptr);

    void setApplications(const QList<Application> &applications);
    void setOrientation(Qt::Orientation orientation);
    Qt::Orientation orientation() const;

Q_SIGNALS:
    void applicationActivated(const QString &applicationId);
    void applicationMenuRequested(const QString &applicationId, const QPoint &position);

private:
    QBoxLayout *m_layout = nullptr;
    QHash<QString, RunningAppWidget *> m_apps;
    Qt::Orientation m_orientation = Qt::Vertical;
};

} // namespace bqs::shell
