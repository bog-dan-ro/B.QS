#pragma once

#include <QString>
#include <QStringList>

namespace bqs::shell {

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

    bool terminal = false;
    bool noDisplay = false;
    bool dbusActivatable = false;

    bool operator==(const ApplicationEntry &other) const = default;
};

} // namespace bqs::shell
