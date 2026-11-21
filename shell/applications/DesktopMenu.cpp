#include "shell/applications/DesktopMenu.hpp"

#include "shell/applications/ApplicationIcon.hpp"
#include "shell/applications/DesktopEntry.hpp"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QXmlStreamReader>

namespace bqs::shell {
namespace {

QString defaultIconForCategory(const QString &key)
{
    if (key.compare(QLatin1String("AudioVideo"), Qt::CaseInsensitive) == 0
        || key.compare(QLatin1String("Multimedia"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("applications-multimedia");
    if (key.compare(QLatin1String("Development"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("applications-development");
    if (key.compare(QLatin1String("Education"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("applications-education");
    if (key.compare(QLatin1String("Game"), Qt::CaseInsensitive) == 0
        || key.compare(QLatin1String("Games"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("applications-games");
    if (key.compare(QLatin1String("Graphics"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("applications-graphics");
    if (key.compare(QLatin1String("Network"), Qt::CaseInsensitive) == 0
        || key.compare(QLatin1String("Internet"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("applications-internet");
    if (key.compare(QLatin1String("Office"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("applications-office");
    if (key.compare(QLatin1String("Science"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("applications-science");
    if (key.compare(QLatin1String("Settings"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("preferences-system");
    if (key.compare(QLatin1String("System"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("applications-system");
    if (key.compare(QLatin1String("Utility"), Qt::CaseInsensitive) == 0
        || key.compare(QLatin1String("Utilities"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("applications-utilities");
    if (key.contains(QLatin1String("chrome"), Qt::CaseInsensitive))
        return QStringLiteral("google-chrome");
    if (key.contains(QLatin1String("wine"), Qt::CaseInsensitive))
        return QStringLiteral("wine");
    return QStringLiteral("applications-other");
}

} // namespace

DesktopMenu::DesktopMenu() = default;

DesktopMenu::Element::Tag DesktopMenu::tagFromName(QStringView name)
{
    if (name == QLatin1String("Menu"))
        return Element::Tag::Menu;
    if (name == QLatin1String("Name"))
        return Element::Tag::Name;
    if (name == QLatin1String("Directory"))
        return Element::Tag::Directory;
    if (name == QLatin1String("AppDir"))
        return Element::Tag::AppDir;
    if (name == QLatin1String("DefaultAppDirs"))
        return Element::Tag::DefaultAppDirs;
    if (name == QLatin1String("DirectoryDir"))
        return Element::Tag::DirectoryDir;
    if (name == QLatin1String("DefaultDirectoryDirs"))
        return Element::Tag::DefaultDirectoryDirs;
    if (name == QLatin1String("DefaultMergeDirs"))
        return Element::Tag::DefaultMergeDirs;
    if (name == QLatin1String("MergeDir"))
        return Element::Tag::MergeDir;
    if (name == QLatin1String("MergeFile"))
        return Element::Tag::MergeFile;
    if (name == QLatin1String("Include"))
        return Element::Tag::Include;
    if (name == QLatin1String("Exclude"))
        return Element::Tag::Exclude;
    if (name == QLatin1String("Filename"))
        return Element::Tag::Filename;
    if (name == QLatin1String("Category"))
        return Element::Tag::Category;
    if (name == QLatin1String("All"))
        return Element::Tag::All;
    if (name == QLatin1String("And"))
        return Element::Tag::And;
    if (name == QLatin1String("Or"))
        return Element::Tag::Or;
    if (name == QLatin1String("Not"))
        return Element::Tag::Not;
    if (name == QLatin1String("OnlyUnallocated"))
        return Element::Tag::OnlyUnallocated;
    if (name == QLatin1String("NotOnlyUnallocated"))
        return Element::Tag::NotOnlyUnallocated;
    if (name == QLatin1String("Deleted"))
        return Element::Tag::Deleted;
    if (name == QLatin1String("NotDeleted"))
        return Element::Tag::NotDeleted;
    if (name == QLatin1String("Move"))
        return Element::Tag::Move;
    if (name == QLatin1String("Old"))
        return Element::Tag::Old;
    if (name == QLatin1String("New"))
        return Element::Tag::New;
    if (name == QLatin1String("Layout"))
        return Element::Tag::Layout;
    if (name == QLatin1String("DefaultLayout"))
        return Element::Tag::DefaultLayout;
    return Element::Tag::Unknown;
}

DesktopMenu::Element DesktopMenu::parseXmlFile(const QString &filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};

    QXmlStreamReader reader(&file);
    QList<Element> stack;
    Element root;

    while (!reader.atEnd()) {
        const auto token = reader.readNext();
        if (token == QXmlStreamReader::StartElement) {
            Element elem;
            elem.tag = tagFromName(reader.name());
            for (const auto &attr : reader.attributes())
                elem.attributes.insert(attr.name().toString(), attr.value().toString());
            stack.append(elem);
        } else if (token == QXmlStreamReader::Characters) {
            if (!stack.isEmpty()) {
                const QString text = reader.text().toString().trimmed();
                if (!text.isEmpty())
                    stack.last().text.append(text);
            }
        } else if (token == QXmlStreamReader::EndElement) {
            if (!stack.isEmpty()) {
                Element finished = stack.takeLast();
                if (!stack.isEmpty())
                    stack.last().children.append(std::move(finished));
                else
                    root = std::move(finished);
            }
        }
    }

    return root;
}

QString DesktopMenu::defaultMenuPath()
{
    const QString menuPrefix = qEnvironmentVariable("XDG_MENU_PREFIX");
    const QString configHome = qEnvironmentVariable("XDG_CONFIG_HOME");
    const QString userConfig = configHome.trimmed().isEmpty() ? (QDir::homePath() + QStringLiteral("/.config"))
                                                              : configHome;
    QString configDirs = qEnvironmentVariable("XDG_CONFIG_DIRS");
    if (configDirs.trimmed().isEmpty())
        configDirs = QStringLiteral("/etc/xdg");

    QStringList searchDirs = configDirs.split(QDir::listSeparator(), Qt::SkipEmptyParts);
    searchDirs.prepend(userConfig);

    // 1. If prefix is set, check ${prefix}applications.menu
    if (!menuPrefix.isEmpty()) {
        const QString fileName = menuPrefix + QStringLiteral("applications.menu");
        for (const QString &dir : searchDirs) {
            const QString candidate = QDir::cleanPath(dir + QStringLiteral("/menus/") + fileName);
            if (QFile::exists(candidate))
                return candidate;
        }
    }

    // 2. Check applications.menu
    for (const QString &dir : searchDirs) {
        const QString candidate = QDir::cleanPath(dir + QStringLiteral("/menus/applications.menu"));
        if (QFile::exists(candidate))
            return candidate;
    }

    // 3. Check common desktop prefixes if prefix was not set
    for (const QString &prefix :
         { QStringLiteral("plasma-"), QStringLiteral("gnome-"), QStringLiteral("xfce-"), QStringLiteral("lxqt-") }) {
        const QString fileName = prefix + QStringLiteral("applications.menu");
        for (const QString &dir : searchDirs) {
            const QString candidate = QDir::cleanPath(dir + QStringLiteral("/menus/") + fileName);
            if (QFile::exists(candidate))
                return candidate;
        }
    }

    return {};
}

QStringList DesktopMenu::defaultDirectoryDirs()
{
    QString dataHome = qEnvironmentVariable("XDG_DATA_HOME");
    if (dataHome.trimmed().isEmpty())
        dataHome = QDir::homePath() + QStringLiteral("/.local/share");

    QString rawDataDirs = qEnvironmentVariable("XDG_DATA_DIRS");
    if (rawDataDirs.trimmed().isEmpty())
        rawDataDirs = QStringLiteral("/usr/local/share:/usr/share");

    QStringList dataDirectories = rawDataDirs.split(QDir::listSeparator(), Qt::SkipEmptyParts);
    dataDirectories.prepend(dataHome);

    QStringList result;
    for (const QString &dir : dataDirectories) {
        const QString candidate = QDir::cleanPath(dir + QStringLiteral("/desktop-directories"));
        if (!result.contains(candidate))
            result.append(candidate);
    }
    return result;
}

QStringList DesktopMenu::defaultMergeDirs(const QString &menuBaseName)
{
    const QString configHome = qEnvironmentVariable("XDG_CONFIG_HOME");
    const QString userConfig = configHome.trimmed().isEmpty() ? (QDir::homePath() + QStringLiteral("/.config"))
                                                              : configHome;
    QString configDirs = qEnvironmentVariable("XDG_CONFIG_DIRS");
    if (configDirs.trimmed().isEmpty())
        configDirs = QStringLiteral("/etc/xdg");

    QStringList searchDirs = configDirs.split(QDir::listSeparator(), Qt::SkipEmptyParts);
    searchDirs.prepend(userConfig);

    QStringList result;
    const QString subDir = QStringLiteral("/menus/") + menuBaseName + QStringLiteral("-merged");
    for (const QString &dir : searchDirs) {
        const QString candidate = QDir::cleanPath(dir + subDir);
        if (QDir(candidate).exists() && !result.contains(candidate))
            result.append(candidate);
    }
    return result;
}

QStringList DesktopMenu::defaultAppDirs()
{
    QString dataHome = qEnvironmentVariable("XDG_DATA_HOME");
    if (dataHome.trimmed().isEmpty())
        dataHome = QDir::homePath() + QStringLiteral("/.local/share");

    QString rawDataDirs = qEnvironmentVariable("XDG_DATA_DIRS");
    if (rawDataDirs.trimmed().isEmpty())
        rawDataDirs = QStringLiteral("/usr/local/share:/usr/share");

    QStringList dataDirectories = rawDataDirs.split(QDir::listSeparator(), Qt::SkipEmptyParts);
    dataDirectories.prepend(dataHome);

    QStringList result;
    const QString userLocalAppDir = QDir::cleanPath(QDir::homePath() + QStringLiteral("/.local/applications"));
    if (QDir(userLocalAppDir).exists())
        result.append(userLocalAppDir);

    for (const QString &dir : dataDirectories) {
        const QString candidate = QDir::cleanPath(dir + QStringLiteral("/applications"));
        if (!result.contains(candidate))
            result.append(candidate);
    }
    return result;
}

void DesktopMenu::mergeTree(Element &root, const QString &currentFilePath, QSet<QString> &visitedFiles)
{
    bool changed = true;
    while (changed) {
        changed = false;
        QList<Element> newChildren;
        for (Element &child : root.children) {
            if (child.tag == Element::Tag::DefaultMergeDirs) {
                changed = true;
                const QString baseName = QFileInfo(currentFilePath).completeBaseName();
                const QStringList mergeDirs = defaultMergeDirs(baseName.isEmpty() ? QStringLiteral("applications") : baseName);
                for (const QString &dirPath : mergeDirs) {
                    Element mergeElem;
                    mergeElem.tag = Element::Tag::MergeDir;
                    mergeElem.text = dirPath;
                    newChildren.append(mergeElem);
                }
            } else if (child.tag == Element::Tag::MergeDir) {
                changed = true;
                QString dirPath = child.text;
                if (!dirPath.isEmpty() && QDir::isRelativePath(dirPath))
                    dirPath = QDir::cleanPath(QFileInfo(currentFilePath).dir().filePath(dirPath));
                const QDir dir(dirPath);
                if (dir.exists()) {
                    const QStringList menuFiles = dir.entryList({ QStringLiteral("*.menu") }, QDir::Files);
                    for (const QString &file : menuFiles) {
                        const QString fullPath = dir.filePath(file);
                        if (!visitedFiles.contains(fullPath)) {
                            visitedFiles.insert(fullPath);
                            Element merged = parseXmlFile(fullPath);
                            if (merged.tag == Element::Tag::Menu) {
                                mergeTree(merged, fullPath, visitedFiles);
                                for (Element &mergedChild : merged.children) {
                                    if (mergedChild.tag != Element::Tag::Name)
                                        newChildren.append(std::move(mergedChild));
                                }
                            }
                        }
                    }
                }
            } else if (child.tag == Element::Tag::MergeFile) {
                changed = true;
                QString targetFile;
                if (child.attributes.value(QStringLiteral("type")) == QLatin1String("parent")) {
                    const QString configDirs = qEnvironmentVariable("XDG_CONFIG_DIRS", QStringLiteral("/etc/xdg"));
                    const QStringList searchDirs = configDirs.split(QDir::listSeparator(), Qt::SkipEmptyParts);
                    const QString relName = QStringLiteral("menus/applications.menu");
                    for (const QString &dir : searchDirs) {
                        const QString candidate = QDir::cleanPath(dir + QLatin1Char('/') + relName);
                        if (candidate != currentFilePath && QFile::exists(candidate)) {
                            targetFile = candidate;
                            break;
                        }
                    }
                } else {
                    targetFile = child.text;
                    if (!targetFile.isEmpty() && QDir::isRelativePath(targetFile))
                        targetFile = QDir::cleanPath(QFileInfo(currentFilePath).dir().filePath(targetFile));
                }

                if (!targetFile.isEmpty() && QFile::exists(targetFile) && !visitedFiles.contains(targetFile)) {
                    visitedFiles.insert(targetFile);
                    Element merged = parseXmlFile(targetFile);
                    if (merged.tag == Element::Tag::Menu) {
                        mergeTree(merged, targetFile, visitedFiles);
                        for (Element &mergedChild : merged.children) {
                            if (mergedChild.tag != Element::Tag::Name)
                                newChildren.append(std::move(mergedChild));
                        }
                    }
                }
            } else {
                if (child.tag == Element::Tag::Menu)
                    mergeTree(child, currentFilePath, visitedFiles);
                newChildren.append(std::move(child));
            }
        }
        root.children = std::move(newChildren);
    }
}

void DesktopMenu::consolidateChildMenus(Element &menu)
{
    QHash<QString, qsizetype> lastMenuIndexByName;
    for (qsizetype i = 0; i < menu.children.size(); ++i) {
        if (menu.children.at(i).tag == Element::Tag::Menu) {
            QString menuName;
            for (const Element &childElem : menu.children.at(i).children) {
                if (childElem.tag == Element::Tag::Name) {
                    menuName = childElem.text;
                    break;
                }
            }
            if (!menuName.isEmpty())
                lastMenuIndexByName.insert(menuName, i);
        }
    }

    QList<Element> consolidated;
    for (qsizetype i = 0; i < menu.children.size(); ++i) {
        Element &child = menu.children[i];
        if (child.tag != Element::Tag::Menu) {
            consolidated.append(std::move(child));
            continue;
        }

        QString menuName;
        for (const Element &childElem : child.children) {
            if (childElem.tag == Element::Tag::Name) {
                menuName = childElem.text;
                break;
            }
        }

        const auto it = lastMenuIndexByName.constFind(menuName);
        if (it != lastMenuIndexByName.cend() && *it != i) {
            // Merge children of this earlier menu into the last menu with this name
            Element &lastMenu = menu.children[*it];
            for (Element &earlierChild : child.children) {
                if (earlierChild.tag != Element::Tag::Name)
                    lastMenu.children.append(std::move(earlierChild));
            }
            continue;
        }

        consolidateChildMenus(child);
        consolidated.append(std::move(child));
    }
    menu.children = std::move(consolidated);
}

void DesktopMenu::consolidateDirectives(Element &menu)
{
    QList<Element> consolidated;
    for (Element &child : menu.children) {
        if (child.tag == Element::Tag::DefaultAppDirs) {
            const QStringList appDirs = defaultAppDirs();
            for (const QString &dir : appDirs) {
                Element appDirElem;
                appDirElem.tag = Element::Tag::AppDir;
                appDirElem.text = dir;
                consolidated.append(appDirElem);
            }
        } else if (child.tag == Element::Tag::DefaultDirectoryDirs) {
            const QStringList dirDirs = defaultDirectoryDirs();
            for (const QString &dir : dirDirs) {
                Element dirDirElem;
                dirDirElem.tag = Element::Tag::DirectoryDir;
                dirDirElem.text = dir;
                consolidated.append(dirDirElem);
            }
        } else {
            if (child.tag == Element::Tag::Menu)
                consolidateDirectives(child);
            consolidated.append(std::move(child));
        }
    }
    menu.children = std::move(consolidated);
}

void DesktopMenu::removeDeleted(Element &menu)
{
    QList<Element> remaining;
    for (Element &child : menu.children) {
        if (child.tag == Element::Tag::Menu) {
            bool isDeleted = false;
            for (const Element &sub : child.children) {
                if (sub.tag == Element::Tag::Deleted)
                    isDeleted = true;
                else if (sub.tag == Element::Tag::NotDeleted)
                    isDeleted = false;
            }
            if (isDeleted)
                continue;
            removeDeleted(child);
        }
        remaining.append(std::move(child));
    }
    menu.children = std::move(remaining);
}

DesktopMenu::DirectoryMeta DesktopMenu::resolveDirectoryMeta(const QStringList &directoryFiles,
                                                             const QStringList &directoryDirs,
                                                             const QStringList &localeCandidates)
{
    for (qsizetype f = directoryFiles.size() - 1; f >= 0; --f) {
        const QString &dirFile = directoryFiles.at(f);
        for (const QString &dir : directoryDirs) {
            const QString candidate = QDir::cleanPath(dir + QLatin1Char('/') + dirFile);
            if (QFile::exists(candidate)) {
                const auto entry = DesktopEntry::readDirectory(candidate, localeCandidates);
                if (entry)
                    return { entry->name, entry->comment, entry->icon };
            }
        }
    }
    return {};
}

void DesktopMenu::buildCategoryHierarchy(const Element &menuElement, DesktopMenuCategory &outCategory,
                                         const QString &parentPath, const QStringList &directoryDirs,
                                         const QStringList &localeCandidates)
{
    QString menuName;
    QStringList directoryFiles;
    QStringList localDirectoryDirs = directoryDirs;

    for (const Element &child : menuElement.children) {
        if (child.tag == Element::Tag::Name && menuName.isEmpty())
            menuName = child.text;
        else if (child.tag == Element::Tag::Directory)
            directoryFiles.append(child.text);
        else if (child.tag == Element::Tag::DirectoryDir)
            localDirectoryDirs.append(child.text);
    }

    outCategory.name = menuName;
    outCategory.key = parentPath.isEmpty() ? menuName : (parentPath + QLatin1Char('/') + menuName);

    const DirectoryMeta meta = resolveDirectoryMeta(directoryFiles, localDirectoryDirs, localeCandidates);
    outCategory.title = meta.name.isEmpty() ? menuName : meta.name;
    outCategory.comment = meta.comment;
    outCategory.iconName = meta.icon.isEmpty() ? defaultIconForCategory(menuName) : meta.icon;
    outCategory.icon = themedIcon({outCategory.iconName, defaultIconForCategory(menuName),
                                   QStringLiteral("applications-other")});

    for (const Element &child : menuElement.children) {
        if (child.tag == Element::Tag::Menu) {
            DesktopMenuCategory subCategory;
            buildCategoryHierarchy(child, subCategory, outCategory.key, localDirectoryDirs, localeCandidates);
            outCategory.subcategories.append(std::move(subCategory));
        }
    }
}

bool DesktopMenu::load(const QString &menuFilePath, const QStringList &localeCandidates)
{
    QString filePath = menuFilePath;
    if (filePath.isEmpty())
        filePath = defaultMenuPath();
    if (filePath.isEmpty() || !QFile::exists(filePath))
        return false;

    m_localeCandidates = localeCandidates.isEmpty() ? DesktopEntry::currentLocaleCandidates() : localeCandidates;
    m_rootElement = parseXmlFile(filePath);
    if (m_rootElement.tag != Element::Tag::Menu)
        return false;

    QSet<QString> visitedFiles{ filePath };
    mergeTree(m_rootElement, filePath, visitedFiles);
    consolidateChildMenus(m_rootElement);
    consolidateDirectives(m_rootElement);
    removeDeleted(m_rootElement);

    m_directoryDirs = defaultDirectoryDirs();
    for (const Element &child : m_rootElement.children) {
        if (child.tag == Element::Tag::DirectoryDir && !m_directoryDirs.contains(child.text))
            m_directoryDirs.prepend(child.text);
    }

    m_categories.clear();
    for (const Element &child : m_rootElement.children) {
        if (child.tag == Element::Tag::Menu) {
            DesktopMenuCategory category;
            buildCategoryHierarchy(child, category, {}, m_directoryDirs, m_localeCandidates);
            m_categories.append(std::move(category));
        }
    }

    return true;
}

void DesktopMenu::loadDefault(const QStringList &localeCandidates)
{
    m_localeCandidates = localeCandidates.isEmpty() ? DesktopEntry::currentLocaleCandidates() : localeCandidates;
    m_categories.clear();

    struct Spec
    {
        const char *key;
        const char *title;
        const char *icon;
    };

    static constexpr Spec kSpecs[] = {
        { "Utility", "Utilities", "applications-utilities" },
        { "Development", "Development", "applications-development" },
        { "Education", "Education", "applications-education" },
        { "Game", "Games", "applications-games" },
        { "Graphics", "Graphics", "applications-graphics" },
        { "Network", "Internet", "applications-internet" },
        { "AudioVideo", "Multimedia", "applications-multimedia" },
        { "Office", "Office", "applications-office" },
        { "Science", "Science & Math", "applications-science" },
        { "Settings", "Settings", "preferences-system" },
        { "System", "System", "applications-system" },
    };

    for (const auto &spec : kSpecs) {
        DesktopMenuCategory cat;
        cat.key = QString::fromLatin1(spec.key);
        cat.name = cat.key;
        cat.title = QString::fromLatin1(spec.title);
        cat.iconName = QString::fromLatin1(spec.icon);
        cat.icon = themedIcon({cat.iconName, QStringLiteral("applications-other")});
        m_categories.append(std::move(cat));
    }

    DesktopMenuCategory other;
    other.key = QStringLiteral("Other");
    other.name = other.key;
    other.title = QStringLiteral("Other");
    other.iconName = QStringLiteral("applications-other");
    other.icon = themedIcon({other.iconName});
    m_categories.append(std::move(other));
}

bool DesktopMenu::matchesRule(const Element &rule, const ApplicationEntry &app)
{
    switch (rule.tag) {
    case Element::Tag::Filename:
        return app.id.compare(rule.text, Qt::CaseInsensitive) == 0;
    case Element::Tag::Category:
        return app.categories.contains(rule.text, Qt::CaseInsensitive)
            || (rule.text == QLatin1String("Game") && app.categories.contains(QStringLiteral("Games"), Qt::CaseInsensitive))
            || (rule.text == QLatin1String("AudioVideo") && (app.categories.contains(QStringLiteral("Audio"), Qt::CaseInsensitive)
                                                             || app.categories.contains(QStringLiteral("Video"), Qt::CaseInsensitive)));
    case Element::Tag::All:
        return true;
    case Element::Tag::And:
        for (const Element &child : rule.children) {
            if (!matchesRule(child, app))
                return false;
        }
        return true;
    case Element::Tag::Or:
        for (const Element &child : rule.children) {
            if (matchesRule(child, app))
                return true;
        }
        return false;
    case Element::Tag::Not:
        for (const Element &child : rule.children) {
            if (matchesRule(child, app))
                return false;
        }
        return true;
    case Element::Tag::Include:
    case Element::Tag::Exclude:
        for (const Element &child : rule.children) {
            if (matchesRule(child, app))
                return true;
        }
        return false;
    default:
        return false;
    }
}

void DesktopMenu::resolveQueries(DesktopMenuCategory &category, const Element &menuElement,
                                 const QList<ApplicationEntry> &applications,
                                 QSet<QString> &allocatedIds, bool unallocatedPass)
{
    bool onlyUnalloc = false;
    for (const Element &child : menuElement.children) {
        if (child.tag == Element::Tag::OnlyUnallocated)
            onlyUnalloc = true;
        else if (child.tag == Element::Tag::NotOnlyUnallocated)
            onlyUnalloc = false;
    }

    if (onlyUnalloc == unallocatedPass) {
        QList<QString> matched;
        for (const Element &child : menuElement.children) {
            if (child.tag == Element::Tag::Include) {
                for (const ApplicationEntry &app : applications) {
                    if (unallocatedPass && allocatedIds.contains(app.id))
                        continue;
                    if (matchesRule(child, app)) {
                        if (!matched.contains(app.id))
                            matched.append(app.id);
                        allocatedIds.insert(app.id);
                    }
                }
            } else if (child.tag == Element::Tag::Exclude) {
                for (qsizetype m = matched.size() - 1; m >= 0; --m) {
                    const QString &appId = matched.at(m);
                    for (const ApplicationEntry &app : applications) {
                        if (app.id == appId && matchesRule(child, app)) {
                            matched.removeAt(m);
                            break;
                        }
                    }
                }
            }
        }
        for (const QString &id : std::as_const(matched))
            category.appIds.insert(id);
    }

    // Recurse into subcategories
    for (Element &child : const_cast<Element&>(menuElement).children) {
        if (child.tag == Element::Tag::Menu) {
            QString subName;
            for (const Element &sc : child.children) {
                if (sc.tag == Element::Tag::Name) {
                    subName = sc.text;
                    break;
                }
            }
            for (DesktopMenuCategory &subCat : category.subcategories) {
                if (subCat.name == subName) {
                    resolveQueries(subCat, child, applications, allocatedIds, unallocatedPass);
                    break;
                }
            }
        }
    }
}

void DesktopMenu::resolve(const QList<ApplicationEntry> &applications)
{
    if (m_rootElement.tag != Element::Tag::Menu) {
        // Fallback resolution for synthetic default categories
        QSet<QString> allocated;
        for (DesktopMenuCategory &cat : m_categories) {
            if (cat.key == QLatin1String("Other"))
                continue;
            for (const ApplicationEntry &app : applications) {
                if (app.categories.contains(cat.key, Qt::CaseInsensitive)
                    || (cat.key == QLatin1String("Game") && app.categories.contains(QStringLiteral("Games"), Qt::CaseInsensitive))
                    || (cat.key == QLatin1String("AudioVideo") && (app.categories.contains(QStringLiteral("Audio"), Qt::CaseInsensitive)
                                                                   || app.categories.contains(QStringLiteral("Video"), Qt::CaseInsensitive)))) {
                    cat.appIds.insert(app.id);
                    allocated.insert(app.id);
                }
            }
        }
        for (DesktopMenuCategory &cat : m_categories) {
            if (cat.key == QLatin1String("Other")) {
                for (const ApplicationEntry &app : applications) {
                    if (!allocated.contains(app.id))
                        cat.appIds.insert(app.id);
                }
                break;
            }
        }
        return;
    }

    QSet<QString> allocatedIds;

    // Pass 1: Regular menus
    for (DesktopMenuCategory &cat : m_categories) {
        for (const Element &child : m_rootElement.children) {
            if (child.tag == Element::Tag::Menu) {
                QString childName;
                for (const Element &c : child.children) {
                    if (c.tag == Element::Tag::Name) {
                        childName = c.text;
                        break;
                    }
                }
                if (childName == cat.name) {
                    resolveQueries(cat, child, applications, allocatedIds, false);
                    break;
                }
            }
        }
    }

    // Pass 2: OnlyUnallocated menus
    for (DesktopMenuCategory &cat : m_categories) {
        for (const Element &child : m_rootElement.children) {
            if (child.tag == Element::Tag::Menu) {
                QString childName;
                for (const Element &c : child.children) {
                    if (c.tag == Element::Tag::Name) {
                        childName = c.text;
                        break;
                    }
                }
                if (childName == cat.name) {
                    resolveQueries(cat, child, applications, allocatedIds, true);
                    break;
                }
            }
        }
    }
}

const QList<DesktopMenuCategory> &DesktopMenu::categories() const
{
    return m_categories;
}

const DesktopMenuCategory *DesktopMenu::findCategory(const QString &key) const
{
    for (const DesktopMenuCategory &cat : m_categories) {
        if (cat.key == key)
            return &cat;
    }
    return nullptr;
}

} // namespace bqs::shell
