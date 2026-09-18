#include "shell/Session.hpp"

#include <QDebug>
#include <QDir>
#include <QProcess>
#include <QStandardPaths>

namespace bqs::shell {
namespace {

struct Candidate
{
    const char *label;
    const char *executable;
};

//! One terminal is enough; the first one found wins.
constexpr Candidate kTerminals[] = {
    { "Terminal", "weston-terminal" },
    { "Terminal", "foot" },
    { "Terminal", "alacritty" },
    { "Terminal", "kgx" },
};

/*!
 * Every demo that is installed gets an entry.
 *
 * The OpenGL ones are deliberately split by API. Fixed-function hardware like
 * the XVR-1200 has no OpenGL ES at all, so weston-simple-egl's GLES2 lands on a
 * software rasteriser while eglgears, which asks for desktop OpenGL, runs on the
 * card - and glxgears takes the same path through XWayland. Which of them draws
 * quickly is a straight answer to whether a client reached the hardware.
 */
constexpr Candidate kDemos[] = {
    { "Shared memory demo", "weston-simple-shm" },
    { "OpenGL demo", "eglgears_wayland" },
    { "OpenGL demo (X11)", "glxgears" },
    { "OpenGL ES demo", "weston-simple-egl" },
    { "GTK demo", "gtk3-demo" },
    { "GTK 4 demo", "gtk4-demo" },
};

} // namespace

Session::Session(const QString &waylandSocket, QObject *parent)
    : QObject(parent), m_waylandSocket(waylandSocket), m_environment(QProcessEnvironment::systemEnvironment())
{
    m_environment.insert(QStringLiteral("WAYLAND_DISPLAY"), m_waylandSocket);
    m_environment.insert(QStringLiteral("XDG_SESSION_TYPE"), QStringLiteral("wayland"));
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
    m_environment.insert(QStringLiteral("SDL_VIDEODRIVER"), QStringLiteral("wayland"));
    m_environment.insert(QStringLiteral("CLUTTER_BACKEND"), QStringLiteral("wayland"));
    // B.QS draws every frame itself and says so through xdg-decoration; this is
    // the belt and braces for Qt clients that predate the protocol.
    m_environment.insert(QStringLiteral("QT_WAYLAND_DISABLE_WINDOWDECORATION"), QStringLiteral("1"));
    // The host's X display is never inherited: a B.QS session has its own, from
    // XWayland, and it is set once XWayland reports it.
    m_environment.remove(QStringLiteral("DISPLAY"));

    discoverApplications();
}

const QList<Session::Application> &Session::applications() const
{
    return m_applications;
}

const QProcessEnvironment &Session::environment() const
{
    return m_environment;
}

void Session::launch(const Application &application)
{
    auto *process = new QProcess(this);
    process->setProgram(application.executable);
    process->setArguments(application.arguments);
    process->setProcessEnvironment(m_environment);
    process->setProcessChannelMode(QProcess::ForwardedChannels);

    connect(process, &QProcess::errorOccurred, this, [application](QProcess::ProcessError error) {
        qWarning() << "B.QS could not launch" << application.executable << error;
    });
    connect(process, &QProcess::finished, process, &QProcess::deleteLater);

    process->start();
    qInfo().noquote() << "B.QS launched" << application.executable;
}

void Session::setX11Display(const QString &display)
{
    if (display.isEmpty())
        m_environment.remove(QStringLiteral("DISPLAY"));
    else
        m_environment.insert(QStringLiteral("DISPLAY"), display);

    // An X11 application may now be launchable where none was before.
    m_applications.clear();
    discoverApplications();
}

void Session::discoverApplications()
{
    const auto add = [this](const Candidate &candidate) {
        const QString path = QStandardPaths::findExecutable(QString::fromLatin1(candidate.executable));
        if (path.isEmpty())
            return false;
        m_applications.append({ QString::fromLatin1(candidate.label), path, {} });
        return true;
    };

    for (const Candidate &candidate : kTerminals) {
        if (add(candidate))
            break;
    }
    for (const Candidate &candidate : kDemos)
        add(candidate);

    if (m_applications.isEmpty())
        qWarning() << "B.QS found no launchable applications";
}

} // namespace bqs::shell
