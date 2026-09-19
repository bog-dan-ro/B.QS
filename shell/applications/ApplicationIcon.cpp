#include "shell/applications/ApplicationIcon.hpp"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace bqs::shell {

void configureApplicationIconTheme()
{
    QStringList themePaths = QIcon::themeSearchPaths();
    QStringList fallbackPaths = QIcon::fallbackSearchPaths();
    const QStringList dataPaths = QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation);
    for (const QString &dataPath : dataPaths) {
        const QString icons = QDir(dataPath).filePath(QStringLiteral("icons"));
        if (QFileInfo(icons).isDir() && !themePaths.contains(icons))
            themePaths.append(icons);

        const QString pixmaps = QDir(dataPath).filePath(QStringLiteral("pixmaps"));
        if (QFileInfo(pixmaps).isDir() && !fallbackPaths.contains(pixmaps))
            fallbackPaths.append(pixmaps);
    }
    QIcon::setThemeSearchPaths(themePaths);
    QIcon::setFallbackSearchPaths(fallbackPaths);

    if (!QIcon::fallbackThemeName().isEmpty())
        return;
    for (const QString &theme : { QStringLiteral("breeze"), QStringLiteral("Adwaita"), QStringLiteral("hicolor") }) {
        for (const QString &path : std::as_const(themePaths)) {
            if (!QFileInfo(QDir(path).filePath(theme + QStringLiteral("/index.theme"))).isFile())
                continue;
            QIcon::setFallbackThemeName(theme);
            return;
        }
    }
}

QIcon applicationIcon(QStringView iconName)
{
    if (iconName.isEmpty())
        return {};

    const QString name = iconName.toString();
    if (QFileInfo(name).isAbsolute())
        return QIcon(name);
    return QIcon::fromTheme(name);
}

} // namespace bqs::shell
