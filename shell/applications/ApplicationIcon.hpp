#pragma once

#include <QIcon>
#include <QStringList>
#include <QStringView>

namespace bqs::shell {

//! Icon themes on the search path, by directory name. Cursor-only and hidden
//! themes are left out.
QStringList installedIconThemes();

/*!
 * Set up the icon search paths and pick the icon theme.
 *
 * B.QS sets XDG_CURRENT_DESKTOP=BQS, so Qt loads no desktop's platform theme
 * and would use "hicolor" alone - which holds application icons and nothing
 * else: no folders, no MIME types, no menu categories. The theme is \a
 * preferred when that is installed, else $BQS_ICON_THEME, else the first
 * installed of Breeze, Papirus, Oxygen, Adwaita and Tango.
 */
void configureApplicationIconTheme(const QString &preferred = {});

QIcon applicationIcon(QStringView iconName);

/*!
 * The first of \a names the theme has, or a null icon.
 *
 * A "-symbolic" name is tried without the suffix first: menu directories name
 * the monochrome variants, and a menu wants the full-colour ones.
 */
QIcon themedIcon(const QStringList &names);

} // namespace bqs::shell
