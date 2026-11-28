#include "shell/ClientTheme.hpp"

#include <QFile>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QLibraryInfo>
#include <QStyleFactory>

namespace bqs::shell {

namespace {

//! An INI value QSettings reads back as one string. A bare value with a comma is a list.
QString iniValue(const QString &value)
{
    QString escaped = value;
    escaped.replace(QLatin1Char('\\'), QLatin1String("\\\\"));
    escaped.replace(QLatin1Char('"'), QLatin1String("\\\""));
    return QLatin1Char('"') + escaped + QLatin1Char('"');
}

} // namespace

QByteArray clientThemeConfig(const ClientTheme &theme)
{
    QString text;
    text += QLatin1String("# Written by B.QS for the applications it launches; it is rewritten at every start.\n");
    text += QLatin1String("[General]\n");
    text += QLatin1String("icon_theme=") + iniValue(theme.iconTheme.isEmpty() ? QStringLiteral("hicolor") : theme.iconTheme)
            + QLatin1Char('\n');
    // Qt's generic theme says icon-only; the plugin's default would be text beside icon.
    text += QLatin1String("tool_button_style=ToolButtonIconOnly\n");
    text += QLatin1String("\n[Qt]\n");
    if (!theme.style.isEmpty())
        text += QLatin1String("style=") + iniValue(theme.style) + QLatin1Char('\n');
    text += QLatin1String("font=") + iniValue(theme.font.toString()) + QLatin1Char('\n');
    text += QLatin1String("fixedFont=") + iniValue(theme.fixedFont.toString()) + QLatin1Char('\n');
    return text.toUtf8();
}

ClientTheme currentClientTheme()
{
    ClientTheme theme;
    theme.iconTheme = QIcon::themeName();
    // Asked of Qt rather than of a compile-time switch: BQS_HAVE_STYLE is defined for the bqs
    // executable only, not for this library. The clients load the same plugin directory.
    for (const QString &key : QStyleFactory::keys()) {
        if (key.compare(QLatin1String("BQS"), Qt::CaseInsensitive) == 0) {
            theme.style = key;
            break;
        }
    }
    theme.font = QGuiApplication::font();
    theme.fixedFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    return theme;
}

bool lxqtPlatformThemeInstalled()
{
    return QFile::exists(QLibraryInfo::path(QLibraryInfo::PluginsPath) + QLatin1String("/platformthemes/libqtlxqt.so"));
}

} // namespace bqs::shell
