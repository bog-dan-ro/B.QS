#include "shell/Session.hpp"

#include "shell/ShellWidget.hpp"
#include "shell/applications/ApplicationLauncher.hpp"
#include "shell/applications/ApplicationRegistry.hpp"

#include <QDebug>
#include <QDir>
#include <QSaveFile>
#include <QStandardPaths>

namespace bqs::shell {

Session::Session(const QString &waylandSocket, QObject *parent)
    : QObject(parent), m_waylandSocket(waylandSocket), m_environment(QProcessEnvironment::systemEnvironment())
{
    m_environment.insert(QStringLiteral("WAYLAND_DISPLAY"), m_waylandSocket);
    m_environment.insert(QStringLiteral("XDG_SESSION_TYPE"), QStringLiteral("wayland"));
    m_environment.insert(QStringLiteral("XDG_CURRENT_DESKTOP"), QStringLiteral("BQS"));
    m_environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("wayland"));
#ifdef BQS_HAVE_STYLE
    m_environment.insert(QStringLiteral("QT_STYLE_OVERRIDE"), QStringLiteral("BQS"));
    QStringList pluginPaths;
    const QString inheritedPluginPath = m_environment.value(QStringLiteral("QT_PLUGIN_PATH"));
    if (!inheritedPluginPath.isEmpty())
        pluginPaths = inheritedPluginPath.split(QDir::listSeparator(), Qt::SkipEmptyParts);
    for (const QString &path :
         { QStringLiteral(BQS_STYLE_PLUGIN_BUILD_PATH), QStringLiteral(BQS_STYLE_PLUGIN_INSTALL_PATH) }) {
        if (QDir(path).exists() && !pluginPaths.contains(path))
            pluginPaths.prepend(path);
    }
    if (!pluginPaths.isEmpty())
        m_environment.insert(QStringLiteral("QT_PLUGIN_PATH"), pluginPaths.join(QDir::listSeparator()));
#endif
    m_environment.insert(QStringLiteral("GDK_BACKEND"), QStringLiteral("wayland"));
#if Q_BYTE_ORDER == Q_BIG_ENDIAN
    // QtWayland reads these SHM formats as host-order QImage pixels.
    if (!m_environment.contains(QStringLiteral("MOZ_WAYLAND_SHM_HOST_ORDER")))
        m_environment.insert(QStringLiteral("MOZ_WAYLAND_SHM_HOST_ORDER"), QStringLiteral("1"));
#endif
    m_environment.insert(QStringLiteral("SDL_VIDEODRIVER"), QStringLiteral("wayland"));
    // SDL emulates a fullscreen video mode on Wayland by scaling its buffer
    // with wp_viewport, and by default it stretches the mode over the output
    // (GetModeScaleMethod() in SDL_waylandwindow.c): a 5:4 game fills a 16:9
    // screen.  "aspect" makes it ask for the mode's own shape, which B.QS
    // centres on a black fill.  A value the user set is kept.
    if (!m_environment.contains(QStringLiteral("SDL_VIDEO_WAYLAND_MODE_SCALING")))
        m_environment.insert(QStringLiteral("SDL_VIDEO_WAYLAND_MODE_SCALING"), QStringLiteral("aspect"));
    m_environment.insert(QStringLiteral("CLUTTER_BACKEND"), QStringLiteral("wayland"));
    // B.QS draws every frame itself and says so through xdg-decoration; this is
    // the belt and braces for Qt clients that predate the protocol.
    m_environment.insert(QStringLiteral("QT_WAYLAND_DISABLE_WINDOWDECORATION"), QStringLiteral("1"));
    // The host's X display is never inherited: a B.QS session has its own, from
    // XWayland, and it is set once XWayland reports it.
    m_environment.remove(QStringLiteral("DISPLAY"));
    // The shell's own repaint switches are not the clients' business.
    ShellWidget::restoreClientEnvironment(m_environment);

    m_applicationRegistry = new ApplicationRegistry(this);
    m_applicationLauncher = new ApplicationLauncher(this);
    m_applicationLauncher->setEnvironment(m_environment);
    connect(m_applicationRegistry, &ApplicationRegistry::applicationsChanged, this, &Session::applicationsChanged);
    connect(m_applicationLauncher, &ApplicationLauncher::launchFailed, this,
            [](const QString &desktopId, const QString &message) {
                qWarning().noquote() << "B.QS could not launch" << desktopId << message;
            });
}

const QList<ApplicationEntry> &Session::applications() const
{
    return m_applicationRegistry->visibleApplications();
}

const DesktopMenu &Session::desktopMenu() const
{
    return m_applicationRegistry->desktopMenu();
}

const QProcessEnvironment &Session::environment() const
{
    return m_environment;
}

ApplicationRegistry *Session::applicationRegistry() const
{
    return m_applicationRegistry;
}

QString Session::launchedProgram(quint64 inode) const
{
    return m_applicationLauncher->launchedProgram(inode);
}

void Session::launch(const ApplicationEntry &application, const QList<QUrl> &urls)
{
    m_applicationLauncher->launch(application, urls);
}

bool Session::setUpClientTheme(const QString &directory, bool pluginInstalled)
{
    // A platform theme the user chose (qt6ct, a KDE one) is theirs to keep.
    if (!pluginInstalled || m_environment.contains(QStringLiteral("QT_QPA_PLATFORMTHEME")))
        return false;
    QString root = directory;
    if (root.isEmpty()) {
        const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
        if (runtime.isEmpty())
            return false;
        root = runtime + QStringLiteral("/bqs/xdg");
    }
    const QString folder = root + QStringLiteral("/lxqt");
    if (!QDir().mkpath(folder)) {
        qWarning().noquote() << "B.QS cannot create" << folder << "- clients keep Qt's default icon theme";
        return false;
    }
    m_clientThemeFile = folder + QStringLiteral("/lxqt.conf");
    updateClientTheme();
    if (m_clientThemeFile.isEmpty())
        return false;

    // The plugin reads lxqt.conf through QSettings, which falls back to the system-wide files in
    // XDG_CONFIG_DIRS for any key the user's own file lacks. Ours goes first among them.
    const QString inherited = m_environment.value(QStringLiteral("XDG_CONFIG_DIRS"), QStringLiteral("/etc/xdg"));
    m_environment.insert(QStringLiteral("QT_QPA_PLATFORMTHEME"), QStringLiteral("lxqt"));
    m_environment.insert(QStringLiteral("XDG_CONFIG_DIRS"), root + QLatin1Char(':') + inherited);
    m_applicationLauncher->setEnvironment(m_environment);
    return true;
}

void Session::updateClientTheme()
{
    if (m_clientThemeFile.isEmpty())
        return;
    QSaveFile file(m_clientThemeFile);
    if (!file.open(QIODevice::WriteOnly) || file.write(clientThemeConfig(currentClientTheme())) < 0
        || !file.commit()) {
        qWarning().noquote() << "B.QS cannot write" << m_clientThemeFile << "-" << file.errorString();
        m_clientThemeFile.clear();
    }
}

void Session::setSshEnvironment(const QString &agentSocket, const QString &askpass)
{
    if (!agentSocket.isEmpty())
        m_environment.insert(QStringLiteral("SSH_AUTH_SOCK"), agentSocket);
    if (!askpass.isEmpty()) {
        m_environment.insert(QStringLiteral("SSH_ASKPASS"), askpass);
        m_environment.insert(QStringLiteral("SSH_ASKPASS_REQUIRE"), QStringLiteral("prefer"));
    }
    m_applicationLauncher->setEnvironment(m_environment);
}

void Session::setX11Display(const QString &display)
{
    if (display.isEmpty())
        m_environment.remove(QStringLiteral("DISPLAY"));
    else
        m_environment.insert(QStringLiteral("DISPLAY"), display);

    m_applicationLauncher->setEnvironment(m_environment);
}

} // namespace bqs::shell
