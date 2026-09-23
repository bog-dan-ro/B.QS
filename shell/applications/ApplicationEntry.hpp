#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace bqs::shell {

struct ApplicationAction
{
    QString id;
    QString name;
    QString icon;
    QString exec;

    bool operator==(const ApplicationAction &other) const = default;
};

struct DirectoryEntry
{
    QString name;
    QString comment;
    QString icon;
    bool noDisplay = false;
    bool hidden = false;

    bool operator==(const DirectoryEntry &other) const = default;
};

struct ApplicationEntry
{
    QString id;
    QString desktopFile;

    QString name;
    QString genericName;
    QString comment;

    QString icon;
    QString exec;
    QString tryExec;
    QString workingDirectory;

    QStringList categories;
    QStringList keywords;
    QStringList mimeTypes;

    QList<ApplicationAction> actions;
    QString startupWMClass;
    bool startupNotify = false;

    bool terminal = false;
    bool noDisplay = false;
    bool dbusActivatable = false;

    bool operator==(const ApplicationEntry &other) const = default;
};

} // namespace bqs::shell
