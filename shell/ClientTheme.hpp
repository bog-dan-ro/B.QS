#pragma once

#include <QByteArray>
#include <QFont>
#include <QString>

namespace bqs::shell {

/*!
 * What B.QS tells the Qt applications it launches about the look of the session.
 *
 * A Qt client of B.QS runs with Qt's generic Unix platform theme, which names
 * "hicolor" as the icon theme. Hicolor has application icons only, so a client
 * that does not choose a theme itself - PCManFM-Qt names Oxygen, which a Debian
 * install does not have - shows no icons for places, drives or folders, however
 * many icon themes are installed. The way to tell a Qt client which theme to use
 * is a platform theme plugin, and lxqt-qtplugin is the one every LXQt application
 * of the desktop already depends on: it reads $XDG_CONFIG_HOME/lxqt/lxqt.conf.
 *
 * The plugin also supplies a font and a toolbar button style of its own, which
 * differ from the generic ones, so the file pins those to what clients had
 * before. It does not need to pin a palette: BQSStyle replaces whatever palette
 * it is given with its own (BQSStyle::polish(QPalette &)).
 */
struct ClientTheme
{
    QString iconTheme;
    //! The widget style's name; empty leaves the plugin's default.
    QString style;
    QFont font;
    QFont fixedFont;
};

//! The lxqt.conf (QSettings INI) that carries \a theme to lxqt-qtplugin.
QByteArray clientThemeConfig(const ClientTheme &theme);

//! The look this process has: its icon theme, style and fonts.
ClientTheme currentClientTheme();

//! Whether lxqt-qtplugin is installed in Qt's own plugin directory.
bool lxqtPlatformThemeInstalled();

} // namespace bqs::shell
