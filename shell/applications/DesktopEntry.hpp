#pragma once

#include "shell/applications/ApplicationEntry.hpp"

#include <optional>

namespace bqs::shell {

class DesktopEntry
{
public:
    struct Result
    {
        std::optional<ApplicationEntry> application;
        bool hidden = false;
    };

    //! Resolve the process locale once, before desktop files are parsed in worker threads.
    static QStringList currentLocaleCandidates();

    static Result read(const QString &fileName, const QString &desktopId, const QStringList &currentDesktops,
                       const QStringList &localeCandidates);

    static std::optional<DirectoryEntry> readDirectory(const QString &fileName,
                                                       const QStringList &localeCandidates);
};

} // namespace bqs::shell
