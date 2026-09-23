#include "shell/applications/DesktopEntry.hpp"

#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QStandardPaths>
#include <QTextStream>

namespace bqs::shell {
namespace {

QString unescape(const QString &value)
{
    QString result;
    result.reserve(value.size());
    bool escaped = false;
    for (const QChar character : value) {
        if (!escaped) {
            if (character == QLatin1Char('\\'))
                escaped = true;
            else
                result.append(character);
            continue;
        }

        escaped = false;
        switch (character.unicode()) {
        case 's':
            result.append(QLatin1Char(' '));
            break;
        case 'n':
            result.append(QLatin1Char('\n'));
            break;
        case 't':
            result.append(QLatin1Char('\t'));
            break;
        case 'r':
            result.append(QLatin1Char('\r'));
            break;
        default:
            result.append(character);
            break;
        }
    }
    if (escaped)
        result.append(QLatin1Char('\\'));
    return result;
}

QStringList splitList(const QString &value)
{
    QStringList result;
    QString item;
    bool escaped = false;
    for (const QChar character : value) {
        if (escaped) {
            item.append(QLatin1Char('\\'));
            item.append(character);
            escaped = false;
        } else if (character == QLatin1Char('\\')) {
            escaped = true;
        } else if (character == QLatin1Char(';')) {
            const QString trimmed = item.trimmed();
            if (!trimmed.isEmpty())
                result.append(unescape(trimmed));
            item.clear();
        } else {
            item.append(character);
        }
    }
    if (escaped)
        item.append(QLatin1Char('\\'));
    const QString trimmed = item.trimmed();
    if (!trimmed.isEmpty())
        result.append(unescape(trimmed));
    return result;
}

bool booleanValue(const QString &value)
{
    return value.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0;
}

QString localizedValue(const QHash<QString, QString> &values, const QString &key, const QStringList &localeCandidates)
{
    for (const QString &locale : localeCandidates) {
        const auto it = values.constFind(key + QLatin1Char('[') + locale + QLatin1Char(']'));
        if (it != values.cend())
            return unescape(*it);
    }
    return unescape(values.value(key));
}

bool intersects(const QStringList &left, const QStringList &right)
{
    for (const QString &value : left) {
        for (const QString &candidate : right) {
            if (value.compare(candidate, Qt::CaseInsensitive) == 0)
                return true;
        }
    }
    return false;
}

bool tryExecExists(const QString &tryExec)
{
    if (tryExec.isEmpty())
        return true;
    if (tryExec.contains(QLatin1Char('/'))) {
        const QFileInfo info(tryExec);
        return info.isFile() && info.isExecutable();
    }
    return !QStandardPaths::findExecutable(tryExec).isEmpty();
}

static void addLocaleVariants(QStringList &list, const QString &localeStr)
{
    if (localeStr.isEmpty() || localeStr == QLatin1String("C") || localeStr == QLatin1String("POSIX"))
        return;

    QString clean = localeStr;
    const qsizetype dot = clean.indexOf(QLatin1Char('.'));
    if (dot >= 0)
        clean.truncate(dot);

    QString modifier;
    const qsizetype at = clean.indexOf(QLatin1Char('@'));
    if (at >= 0) {
        modifier = clean.mid(at + 1);
        clean.truncate(at);
    }

    QString lang;
    QString country;
    const qsizetype underscore = clean.indexOf(QLatin1Char('_'));
    if (underscore >= 0) {
        lang = clean.left(underscore);
        country = clean.mid(underscore + 1);
    } else {
        lang = clean;
    }

    if (!country.isEmpty() && !modifier.isEmpty())
        list.append(lang + QLatin1Char('_') + country + QLatin1Char('@') + modifier);
    if (!country.isEmpty())
        list.append(lang + QLatin1Char('_') + country);
    if (!modifier.isEmpty())
        list.append(lang + QLatin1Char('@') + modifier);
    list.append(lang);
}

} // namespace

QStringList DesktopEntry::currentLocaleCandidates()
{
    QStringList result;
    const QLocale locale;
    addLocaleVariants(result, locale.name());

    for (QString language : locale.uiLanguages()) {
        language.replace(QLatin1Char('-'), QLatin1Char('_'));
        addLocaleVariants(result, language);
    }

    for (const char *envVar : { "LC_ALL", "LC_MESSAGES", "LANG" }) {
        const QString envVal = qEnvironmentVariable(envVar);
        if (!envVal.isEmpty())
            addLocaleVariants(result, envVal);
    }

    result.removeDuplicates();
    return result;
}

DesktopEntry::Result DesktopEntry::read(const QString &fileName, const QString &desktopId,
                                        const QStringList &currentDesktops, const QStringList &localeCandidates)
{
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};

    QHash<QString, QString> values;
    QHash<QString, QHash<QString, QString>> actionValues;
    QString currentGroup;

    QTextStream stream(&file);
    stream.setEncoding(QStringConverter::Utf8);
    while (!stream.atEnd()) {
        QString line = stream.readLine();
        if (!line.isEmpty() && line.back() == QLatin1Char('\r'))
            line.chop(1);
        const QStringView trimmed = QStringView(line).trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#')))
            continue;
        if (trimmed.startsWith(QLatin1Char('[')) && trimmed.endsWith(QLatin1Char(']'))) {
            currentGroup = trimmed.mid(1, trimmed.size() - 2).toString();
            continue;
        }
        const qsizetype equals = line.indexOf(QLatin1Char('='));
        if (equals <= 0)
            continue;

        const QString key = line.left(equals).trimmed();
        const QString val = line.mid(equals + 1).trimmed();

        if (currentGroup == QLatin1String("Desktop Entry")) {
            values.insert(key, val);
        } else if (currentGroup.startsWith(QLatin1String("Desktop Action "))) {
            const QString actionId = currentGroup.mid(15).trimmed();
            if (!actionId.isEmpty())
                actionValues[actionId].insert(key, val);
        }
    }

    Result result;
    result.hidden = booleanValue(values.value(QStringLiteral("Hidden")));
    if (result.hidden || values.value(QStringLiteral("Type")) != QLatin1String("Application"))
        return result;

    const QString name = localizedValue(values, QStringLiteral("Name"), localeCandidates);
    const QString exec = unescape(values.value(QStringLiteral("Exec")));
    const QString tryExec = unescape(values.value(QStringLiteral("TryExec")));
    if (name.isEmpty() || exec.isEmpty() || !tryExecExists(tryExec))
        return result;

    const QStringList onlyShowIn = splitList(values.value(QStringLiteral("OnlyShowIn")));
    const QStringList notShowIn = splitList(values.value(QStringLiteral("NotShowIn")));
    if ((!onlyShowIn.isEmpty() && !intersects(onlyShowIn, currentDesktops)) || intersects(notShowIn, currentDesktops)) {
        return result;
    }

    ApplicationEntry entry;
    entry.id = desktopId;
    entry.desktopFile = fileName;
    entry.name = name;
    entry.genericName = localizedValue(values, QStringLiteral("GenericName"), localeCandidates);
    entry.comment = localizedValue(values, QStringLiteral("Comment"), localeCandidates);
    entry.icon = unescape(values.value(QStringLiteral("Icon")));
    entry.exec = exec;
    entry.tryExec = tryExec;
    entry.workingDirectory = unescape(values.value(QStringLiteral("Path")));
    entry.categories = splitList(values.value(QStringLiteral("Categories")));
    entry.keywords = splitList(values.value(QStringLiteral("Keywords")));
    entry.mimeTypes = splitList(values.value(QStringLiteral("MimeType")));
    entry.terminal = booleanValue(values.value(QStringLiteral("Terminal")));
    entry.noDisplay = booleanValue(values.value(QStringLiteral("NoDisplay")));
    entry.dbusActivatable = booleanValue(values.value(QStringLiteral("DBusActivatable")));
    entry.startupNotify = booleanValue(values.value(QStringLiteral("StartupNotify")));
    entry.startupWMClass = unescape(values.value(QStringLiteral("StartupWMClass")));

    const QStringList actionIds = splitList(values.value(QStringLiteral("Actions")));
    for (const QString &actionId : actionIds) {
        if (actionId.isEmpty())
            continue;
        const auto it = actionValues.constFind(actionId);
        if (it == actionValues.cend())
            continue;
        const auto &act = *it;
        const QString actName = localizedValue(act, QStringLiteral("Name"), localeCandidates);
        const QString actExec = unescape(act.value(QStringLiteral("Exec")));
        if (actName.isEmpty() || actExec.isEmpty())
            continue;
        ApplicationAction action;
        action.id = actionId;
        action.name = actName;
        action.exec = actExec;
        action.icon = unescape(act.value(QStringLiteral("Icon")));
        entry.actions.append(std::move(action));
    }

    result.application = std::move(entry);
    return result;
}

std::optional<DirectoryEntry> DesktopEntry::readDirectory(const QString &fileName,
                                                          const QStringList &localeCandidates)
{
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return std::nullopt;

    QHash<QString, QString> values;
    bool inDesktopEntry = false;
    QTextStream stream(&file);
    stream.setEncoding(QStringConverter::Utf8);
    while (!stream.atEnd()) {
        QString line = stream.readLine();
        if (!line.isEmpty() && line.back() == QLatin1Char('\r'))
            line.chop(1);
        const QStringView trimmed = QStringView(line).trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#')))
            continue;
        if (trimmed.startsWith(QLatin1Char('[')) && trimmed.endsWith(QLatin1Char(']'))) {
            inDesktopEntry = trimmed == QLatin1String("[Desktop Entry]");
            continue;
        }
        if (!inDesktopEntry)
            continue;
        const qsizetype equals = line.indexOf(QLatin1Char('='));
        if (equals <= 0)
            continue;
        values.insert(line.left(equals).trimmed(), line.mid(equals + 1).trimmed());
    }

    const QString type = values.value(QStringLiteral("Type"));
    if (!type.isEmpty() && type != QLatin1String("Directory"))
        return std::nullopt;

    DirectoryEntry entry;
    entry.hidden = booleanValue(values.value(QStringLiteral("Hidden")));
    if (entry.hidden)
        return std::nullopt;

    entry.noDisplay = booleanValue(values.value(QStringLiteral("NoDisplay")));
    entry.name = localizedValue(values, QStringLiteral("Name"), localeCandidates);
    entry.comment = localizedValue(values, QStringLiteral("Comment"), localeCandidates);
    entry.icon = unescape(values.value(QStringLiteral("Icon")));
    return entry;
}

} // namespace bqs::shell
