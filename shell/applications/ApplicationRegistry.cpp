#include "shell/applications/ApplicationRegistry.hpp"

#include "shell/applications/DesktopEntry.hpp"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QSet>
#include <QStandardPaths>
#include <QtConcurrent>

#include <algorithm>

namespace bqs::shell {
namespace {

struct DesktopFileCandidate
{
    QString fileName;
    QString id;
};

QString desktopFileId(const QDir &root, const QString &fileName)
{
    QString relative = root.relativeFilePath(fileName);
    relative.replace(QLatin1Char('/'), QLatin1Char('-'));
    return relative;
}

} // namespace

ApplicationRegistry::ApplicationRegistry(QObject *parent)
    : ApplicationRegistry(xdgApplicationDirectories(), { QStringLiteral("BQS") }, parent)
{
}

ApplicationRegistry::ApplicationRegistry(const QStringList &applicationDirectories, const QStringList &currentDesktops,
                                         QObject *parent)
    : QObject(parent),
      m_applicationDirectories(applicationDirectories),
      m_currentDesktops(currentDesktops),
      m_watcher(this),
      m_reloadTimer(this)
{
    m_reloadTimer.setSingleShot(true);
    m_reloadTimer.setInterval(150);
    connect(&m_reloadTimer, &QTimer::timeout, this, &ApplicationRegistry::reload);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_reloadTimer, qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_reloadTimer, qOverload<>(&QTimer::start));
    reload();
}

void ApplicationRegistry::reload()
{
    QList<DesktopFileCandidate> candidates;
    QStringList watchedDirectories;
    QStringList watchedFiles;
    QSet<QString> seenIds;

    for (const QString &directoryName : std::as_const(m_applicationDirectories)) {
        const QDir root(directoryName);
        if (!root.exists())
            continue;

        QDirIterator directories(directoryName, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        watchedDirectories.append(root.absolutePath());
        while (directories.hasNext())
            watchedDirectories.append(QFileInfo(directories.next()).absoluteFilePath());

        QDirIterator files(directoryName, { QStringLiteral("*.desktop") }, QDir::Files, QDirIterator::Subdirectories);
        while (files.hasNext()) {
            const QString fileName = files.next();
            const QString id = desktopFileId(root, fileName);
            if (seenIds.contains(id))
                continue;
            seenIds.insert(id);
            watchedFiles.append(fileName);

            candidates.append({ fileName, id });
        }
    }

    /*
     * Directory precedence is resolved above on the calling thread. Parsing is
     * independent after that point, so use the global Qt thread pool without
     * weakening the deterministic first-directory-wins rule.
     *
     * QSystemLocale is process-global and its Unix backend is not safe to
     * initialize concurrently. Resolve uiLanguages() here and give every
     * worker the same immutable candidate list.
     */
    const QStringList localeCandidates = DesktopEntry::currentLocaleCandidates();
    QList<ApplicationEntry> applications = QtConcurrent::blockingMappedReduced<QList<ApplicationEntry>>(
            candidates,
            [desktops = m_currentDesktops, localeCandidates](const DesktopFileCandidate &candidate) {
                return DesktopEntry::read(candidate.fileName, candidate.id, desktops, localeCandidates);
            },
            [](QList<ApplicationEntry> &result, DesktopEntry::Result parsed) {
                if (parsed.application)
                    result.append(std::move(*parsed.application));
            },
            QtConcurrent::OrderedReduce | QtConcurrent::SequentialReduce);

    std::sort(applications.begin(), applications.end(),
              [](const ApplicationEntry &left, const ApplicationEntry &right) {
                  const int byName = QString::localeAwareCompare(left.name, right.name);
                  return byName == 0 ? left.id < right.id : byName < 0;
              });

    QList<ApplicationEntry> visible;
    for (const ApplicationEntry &entry : std::as_const(applications)) {
        if (!entry.noDisplay)
            visible.append(entry);
    }

    const bool changed = applications != m_applications;
    m_applications = std::move(applications);
    m_visibleApplications = std::move(visible);
    m_indexById.clear();
    for (qsizetype index = 0; index < m_applications.size(); ++index)
        m_indexById.insert(m_applications.at(index).id, index);
    resetWatches(watchedDirectories, watchedFiles);
    if (changed)
        emit applicationsChanged();
}

const QList<ApplicationEntry> &ApplicationRegistry::applications() const
{
    return m_applications;
}

const QList<ApplicationEntry> &ApplicationRegistry::visibleApplications() const
{
    return m_visibleApplications;
}

const ApplicationEntry *ApplicationRegistry::findById(QStringView desktopId) const
{
    const auto it = m_indexById.constFind(desktopId.toString());
    return it == m_indexById.cend() ? nullptr : &m_applications.at(*it);
}

QStringList ApplicationRegistry::applicationDirectories() const
{
    return m_applicationDirectories;
}

QStringList ApplicationRegistry::xdgApplicationDirectories()
{
    const QString dataHome = qEnvironmentVariable("XDG_DATA_HOME", QDir::homePath() + QStringLiteral("/.local/share"));
    QStringList dataDirectories = qEnvironmentVariable("XDG_DATA_DIRS", QStringLiteral("/usr/local/share:/usr/share"))
                                          .split(QDir::listSeparator(), Qt::SkipEmptyParts);
    dataDirectories.prepend(dataHome);

    QStringList result;
    for (const QString &directory : std::as_const(dataDirectories)) {
        const QString applications = QDir::cleanPath(directory + QStringLiteral("/applications"));
        if (!result.contains(applications))
            result.append(applications);
    }
    return result;
}

void ApplicationRegistry::resetWatches(const QStringList &directories, const QStringList &files)
{
    const QStringList oldDirectories = m_watcher.directories();
    const QStringList oldFiles = m_watcher.files();
    if (!oldDirectories.isEmpty())
        m_watcher.removePaths(oldDirectories);
    if (!oldFiles.isEmpty())
        m_watcher.removePaths(oldFiles);
    if (!directories.isEmpty())
        m_watcher.addPaths(directories);
    if (!files.isEmpty())
        m_watcher.addPaths(files);
}

} // namespace bqs::shell
