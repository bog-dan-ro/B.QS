#pragma once

#include <QString>

/*!
 * The session-bus interface between B.QS and its preference applications.
 *
 * B.QS owns the desktop and the displays: it validates and applies every change
 * and is the only writer of their settings files. Backgrounds and Screen are
 * ordinary Wayland clients - windows with a tab, like any other - that read the
 * current state from here and ask for changes.
 *
 * org.bqs.Desktop at /org/bqs/Desktop
 *   Settings() -> a{sv}              DesktopSettings::toVariantMap()
 *   Apply(a{sv}) -> s                "" on success, else why not
 *   signal Changed()
 *
 * org.bqs.Displays at /org/bqs/Displays
 *   Screens() -> s                   JSON, see ScreenSettings.hpp
 *   Preview(s configurations) -> s   applies, then reverts unless confirmed
 *   Confirm() -> s, Revert() -> s
 *   PreviewPending() -> b, SecondsRemaining() -> i
 *   signal Changed(), PreviewChanged(), RecoveryFailed(s)
 */
namespace bqs::settings::bus {

inline const QString service = QStringLiteral("org.bqs.Shell");
inline const QString desktopPath = QStringLiteral("/org/bqs/Desktop");
inline const QString desktopInterface = QStringLiteral("org.bqs.Desktop");
inline const QString displaysPath = QStringLiteral("/org/bqs/Displays");
inline const QString displaysInterface = QStringLiteral("org.bqs.Displays");

} // namespace bqs::settings::bus
