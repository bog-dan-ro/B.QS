#include "shell/applications/ApplicationIcon.hpp"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

namespace bqs::shell {
namespace {

//! Complete themes, best first. Breeze is what the Debian package depends on.
const QStringList &preferredThemes()
{
    static const QStringList themes = {QStringLiteral("breeze"), QStringLiteral("Papirus"),
                                       QStringLiteral("oxygen"), QStringLiteral("Adwaita"),
                                       QStringLiteral("Tango")};
    return themes;
}

bool isIconTheme(const QString &directory)
{
    const QString index = QDir(directory).filePath(QStringLiteral("index.theme"));
    if (!QFileInfo(index).isFile())
        return false;
    QSettings theme(index, QSettings::IniFormat);
    theme.beginGroup(QStringLiteral("Icon Theme"));
    // A cursor theme has an index.theme too, with no icon directories.
    return !theme.value(QStringLiteral("Directories")).toStringList().isEmpty()
           && !theme.value(QStringLiteral("Hidden"), false).toBool();
}

} // namespace

QStringList installedIconThemes()
{
    QStringList themes;
    for (const QString &path : QIcon::themeSearchPaths()) {
        if (path.startsWith(QLatin1Char(':')))
            continue;
        const QDir directory(path);
        for (const QString &name : directory.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            if (name == QLatin1String("hicolor") || name == QLatin1String("default") || themes.contains(name))
                continue;
            if (isIconTheme(directory.filePath(name)))
                themes.append(name);
        }
    }
    themes.sort(Qt::CaseInsensitive);
    return themes;
}

void configureApplicationIconTheme(const QString &preferred)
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

    const QStringList installed = installedIconThemes();
    QStringList candidates = {preferred, qEnvironmentVariable("BQS_ICON_THEME")};
    candidates += preferredThemes();
    QString theme;
    for (const QString &candidate : std::as_const(candidates)) {
        if (!candidate.isEmpty() && installed.contains(candidate)) {
            theme = candidate;
            break;
        }
    }
    // Any complete theme beats hicolor, which has application icons only.
    if (theme.isEmpty())
        theme = installed.isEmpty() ? QStringLiteral("hicolor") : installed.first();
    QIcon::setThemeName(theme);

    // A theme the user picked may be partial: let a complete one fill the gaps.
    QString fallback = QStringLiteral("hicolor");
    for (const QString &candidate : preferredThemes()) {
        if (candidate != theme && installed.contains(candidate)) {
            fallback = candidate;
            break;
        }
    }
    QIcon::setFallbackThemeName(fallback);
}

QIcon applicationIcon(QStringView iconName)
{
    if (iconName.isEmpty())
        return {};

    const QString name = iconName.toString();
    const QIcon icon = QFileInfo(name).isAbsolute() ? QIcon(name) : QIcon::fromTheme(name);
    if (!icon.isNull())
        return icon;

    // Desktop files in the wild routinely name icons that are not installed
    // with the application.  The launcher must still show a usable entry, and
    // minimal target systems should not depend on a particular desktop theme
    // carrying every application-specific name.
    return QIcon::fromTheme(QStringLiteral("application-x-executable"));
}

QIcon themedIcon(const QStringList &names)
{
    static const QLatin1StringView symbolic("-symbolic");
    for (const QString &name : names) {
        if (name.isEmpty())
            continue;
        if (QFileInfo(name).isAbsolute()) {
            const QIcon icon(name);
            if (!icon.isNull())
                return icon;
            continue;
        }
        if (name.endsWith(symbolic)) {
            const QIcon colour = QIcon::fromTheme(name.chopped(symbolic.size()));
            if (!colour.isNull())
                return colour;
        }
        const QIcon icon = QIcon::fromTheme(name);
        if (!icon.isNull())
            return icon;
    }
    return {};
}

} // namespace bqs::shell
