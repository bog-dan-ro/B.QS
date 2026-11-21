#include "settings/DeskbarSettings.hpp"

#include <QSettings>
#include <QStandardPaths>

namespace bqs::settings {

QString DeskbarSettings::defaultFile()
{
    return qEnvironmentVariable("BQS_DESKBAR_SETTINGS_FILE",
                                QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
                                        + QStringLiteral("/bqs/deskbar.ini"));
}

DeskbarSettings DeskbarSettings::load(const QString &file)
{
    const QSettings stored(file.isEmpty() ? defaultFile() : file, QSettings::IniFormat);
    DeskbarSettings settings;
    for (const QString &id : stored.value(QStringLiteral("pinned")).toStringList()) {
        if (!id.isEmpty() && !settings.pinned.contains(id))
            settings.pinned.append(id);
    }
    return settings;
}

bool DeskbarSettings::save(const QString &file) const
{
    QSettings stored(file.isEmpty() ? defaultFile() : file, QSettings::IniFormat);
    stored.setValue(QStringLiteral("pinned"), pinned);
    stored.sync();
    return stored.status() == QSettings::NoError;
}

} // namespace bqs::settings
