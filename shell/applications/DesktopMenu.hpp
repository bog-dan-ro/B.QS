#pragma once

#include "shell/applications/ApplicationEntry.hpp"

#include <QHash>
#include <QIcon>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

namespace bqs::shell {

struct DesktopMenuCategory
{
    QString key;        //! Menu identifier or path, e.g. "Development"
    QString name;       //! Raw menu name
    QString title;      //! Localized display name
    QString comment;    //! Localized comment
    QString iconName;   //! Icon name
    QIcon icon;         //! Resolved icon
    QSet<QString> appIds; //! Desktop-file IDs assigned to this menu
    QList<DesktopMenuCategory> subcategories;
};

class DesktopMenu
{
public:
    DesktopMenu();

    bool load(const QString &menuFilePath = {}, const QStringList &localeCandidates = {});
    void loadDefault(const QStringList &localeCandidates = {});

    void resolve(const QList<ApplicationEntry> &applications);

    const QList<DesktopMenuCategory> &categories() const;
    const DesktopMenuCategory *findCategory(const QString &key) const;

    static QString defaultMenuPath();
    static QStringList defaultDirectoryDirs();
    static QStringList defaultMergeDirs(const QString &menuBaseName = QStringLiteral("applications"));
    static QStringList defaultAppDirs();

private:
    struct Element
    {
        enum class Tag {
            Menu,
            Name,
            Directory,
            AppDir,
            DefaultAppDirs,
            DirectoryDir,
            DefaultDirectoryDirs,
            DefaultMergeDirs,
            MergeDir,
            MergeFile,
            Include,
            Exclude,
            Filename,
            Category,
            All,
            And,
            Or,
            Not,
            OnlyUnallocated,
            NotOnlyUnallocated,
            Deleted,
            NotDeleted,
            Move,
            Old,
            New,
            Layout,
            DefaultLayout,
            Unknown
        };

        Tag tag = Tag::Unknown;
        QString text;
        QHash<QString, QString> attributes;
        QList<Element> children;
    };

    struct DirectoryMeta
    {
        QString name;
        QString comment;
        QString icon;
    };

    static Element parseXmlFile(const QString &filePath);
    static Element::Tag tagFromName(QStringView name);

    void mergeTree(Element &root, const QString &currentFilePath, QSet<QString> &visitedFiles);
    void consolidateChildMenus(Element &menu);
    void consolidateDirectives(Element &menu);
    void processMoves(Element &menu);
    void removeDeleted(Element &menu);

    void buildCategoryHierarchy(const Element &menuElement, DesktopMenuCategory &outCategory,
                                const QString &parentPath, const QStringList &directoryDirs,
                                const QStringList &localeCandidates);

    DirectoryMeta resolveDirectoryMeta(const QStringList &directoryFiles,
                                       const QStringList &directoryDirs,
                                       const QStringList &localeCandidates);

    static bool matchesRule(const Element &rule, const ApplicationEntry &app);
    void resolveQueries(DesktopMenuCategory &category, const Element &menuElement,
                        const QList<ApplicationEntry> &applications,
                        QSet<QString> &allocatedIds, bool unallocatedPass);

    Element m_rootElement;
    QList<DesktopMenuCategory> m_categories;
    QStringList m_directoryDirs;
    QStringList m_localeCandidates;
};

} // namespace bqs::shell
