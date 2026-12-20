#pragma once

#include <QObject>
#include <QProcessEnvironment>
#include <QString>
#include <QUrl>

#include "shell/ClientTheme.hpp"
#include "shell/applications/ApplicationEntry.hpp"

namespace bqs::shell {

class ApplicationLauncher;
class ApplicationRegistry;
class DesktopMenu;

/*!
 * The desktop session: what B.QS launches and the environment it launches into.
 *
 * B.QS owns the session environment rather than inheriting it: a client started
 * from the Deskbar must talk to the B.QS socket and use the Wayland backend of
 * whatever toolkit it is built on, never the host session it was started from.
 */
class Session final : public QObject
{
    Q_OBJECT

public:
    explicit Session(const QString &waylandSocket, QObject *parent = nullptr);

    const QList<ApplicationEntry> &applications() const;
    const DesktopMenu &desktopMenu() const;
    const QProcessEnvironment &environment() const;
    ApplicationRegistry *applicationRegistry() const;

    void launch(const ApplicationEntry &application, const QList<QUrl> &urls = {});
    //! B.Secret's single sign-on: the program launched from a system entry for that pidfd inode, or empty.
    QString launchedProgram(quint64 inode) const;

    /*!
     * Give the Qt clients this session launches its icon theme, font and toolbar style, through
     * lxqt-qtplugin (see ClientTheme.hpp). The settings go in a file of B.QS's own under \a directory
     * (default: a directory in the runtime dir), reached through XDG_CONFIG_DIRS, so that the user's
     * own ~/.config/lxqt/lxqt.conf, if any, still wins and is never written. Returns whether it is
     * active: not without the plugin, and not when the user chose a platform theme already.
     */
    bool setUpClientTheme(const QString &directory = {}, bool pluginInstalled = lxqtPlatformThemeInstalled());
    //! Rewrite the client theme after the icon theme changed; clients started from now on get it.
    void updateClientTheme();

    //! Tell launched clients about the X display, once XWayland has one.
    void setX11Display(const QString &display);
    /*!
     * The session's SSH setup (B.Secret handoff 05): \a agentSocket as SSH_AUTH_SOCK (empty: left as it
     * is), \a askpass as SSH_ASKPASS with SSH_ASKPASS_REQUIRE=prefer, so that ssh, ssh-add and ssh-agent ask
     * on B.Secret's trusted path rather than in a terminal or a client window (empty: left as it is).
     */
    void setSshEnvironment(const QString &agentSocket, const QString &askpass);

Q_SIGNALS:
    void applicationsChanged();

private:
    QString m_waylandSocket;
    QString m_clientThemeFile;
    QProcessEnvironment m_environment;
    ApplicationRegistry *m_applicationRegistry = nullptr;
    ApplicationLauncher *m_applicationLauncher = nullptr;
};

} // namespace bqs::shell
