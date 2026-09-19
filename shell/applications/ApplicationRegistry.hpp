#pragma once

#include "shell/applications/ApplicationEntry.hpp"

#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QTimer>

namespace bqs::shell {

class ApplicationRegistry final : public QObject
{
    Q_OBJECT

public:
    explicit ApplicationRegistry(QObject *parent = nullptr);
    ApplicationRegistry(const QStringList &applicationDirectories, const QStringList &currentDesktops,
                        QObject *parent = nullptr);

    void reload();

    const QList<ApplicationEntry> &applications() const;
    const QList<ApplicationEntry> &visibleApplications() const;
    const ApplicationEntry *findById(QStringView desktopId) const;
    QStringList applicationDirectories() const;

Q_SIGNALS:
    void applicationsChanged();

private:
    static QStringList xdgApplicationDirectories();
    void resetWatches(const QStringList &directories, const QStringList &files);

    QStringList m_applicationDirectories;
    QStringList m_currentDesktops;
    QList<ApplicationEntry> m_applications;
    QList<ApplicationEntry> m_visibleApplications;
    QHash<QString, qsizetype> m_indexById;
    QFileSystemWatcher m_watcher;
    QTimer m_reloadTimer;
};

} // namespace bqs::shell
