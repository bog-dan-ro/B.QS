#pragma once

#include <QString>
#include <QStringList>

namespace bqs::settings {

/*!
 * What the Deskbar keeps between sessions: the applications pinned to it.
 *
 * Each pin is the id B.QS launches it by - a desktop file id such as
 * "org.kde.konsole.desktop", or a preference application's executable name
 * such as "bqs-display-settings" - in the order the Deskbar shows them. B.QS
 * is the only writer: pins change from the Deskbar and the launcher, not
 * from a preference application, so nothing can apply a stale copy over them.
 */
struct DeskbarSettings
{
    QStringList pinned;

    //! $BQS_DESKBAR_SETTINGS_FILE, else bqs/deskbar.ini in the user's configuration folder.
    static QString defaultFile();
    static DeskbarSettings load(const QString &file = {});
    bool save(const QString &file = {}) const;
};

} // namespace bqs::settings
