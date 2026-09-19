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
            if (!item.isEmpty())
                result.append(unescape(item));
            item.clear();
        } else {
            item.append(character);
        }
    }
    if (escaped)
        item.append(QLatin1Char('\\'));
    if (!item.isEmpty())
        result.append(unescape(item));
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

} // namespace

QStringList DesktopEntry::currentLocaleCandidates()
{
    QStringList result;
    const QLocale locale;
    QString name = locale.name();
    if (!name.isEmpty() && name != QLatin1String("C")) {
        result.append(name);
        const qsizetype separator = name.indexOf(QLatin1Char('_'));
        if (separator > 0)
            result.append(name.left(separator));
    }

    for (QString language : locale.uiLanguages()) {
        language.replace(QLatin1Char('-'), QLatin1Char('_'));
        if (!language.isEmpty())
            result.append(language);
        const qsizetype separator = language.indexOf(QLatin1Char('_'));
        if (separator > 0)
            result.append(language.left(separator));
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
        values.insert(line.left(equals).trimmed(), line.mid(equals + 1));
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
    result.application = std::move(entry);
    return result;
}

} // namespace bqs::shell
