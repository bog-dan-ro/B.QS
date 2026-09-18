#include "platform/XWaylandServer.hpp"

#include <QDebug>
#include <QProcess>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QWaylandCompositor>

#include <wayland-server-core.h>

#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

namespace bqs::platform {
namespace {

//! Clear close-on-exec so that the child keeps the descriptor.
bool inheritable(int fd)
{
    const int flags = fcntl(fd, F_GETFD);
    return flags >= 0 && fcntl(fd, F_SETFD, flags & ~FD_CLOEXEC) == 0;
}

} // namespace

XWaylandServer::XWaylandServer(QWaylandCompositor *compositor, QObject *parent)
    : QObject(parent), m_compositor(compositor)
{
}

XWaylandServer::~XWaylandServer()
{
    if (m_process && m_process->state() != QProcess::NotRunning) {
        m_process->terminate();
        m_process->waitForFinished(2000);
    }
    if (m_windowManagerFd >= 0)
        ::close(m_windowManagerFd);
    if (m_displayReadFd >= 0)
        ::close(m_displayReadFd);
}

bool XWaylandServer::start()
{
    const QString executable = QStandardPaths::findExecutable(QStringLiteral("Xwayland"));
    if (executable.isEmpty()) {
        qInfo() << "B.QS found no Xwayland; X11 applications will not run";
        return false;
    }

    int waylandSockets[2] = { -1, -1 };
    int windowManagerSockets[2] = { -1, -1 };
    int displayPipe[2] = { -1, -1 };
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, waylandSockets) != 0
        || socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, windowManagerSockets) != 0
        || pipe2(displayPipe, O_CLOEXEC) != 0) {
        qWarning() << "B.QS could not create the sockets Xwayland needs";
        return false;
    }

    // Our ends.
    m_windowManagerFd = windowManagerSockets[0];
    m_displayReadFd = displayPipe[0];
    m_client = wl_client_create(m_compositor->display(), waylandSockets[0]);
    if (!m_client) {
        qWarning() << "B.QS could not attach Xwayland to its Wayland display";
        return false;
    }

    // The child's ends, which have to survive the exec.
    const int childWaylandFd = waylandSockets[1];
    const int childWindowManagerFd = windowManagerSockets[1];
    const int childDisplayFd = displayPipe[1];

    m_process = new QProcess(this);
    m_process->setProgram(executable);
    m_process->setArguments({ QStringLiteral("-rootless"), QStringLiteral("-core"),
                              QStringLiteral("-wm"), QString::number(childWindowManagerFd),
                              QStringLiteral("-displayfd"), QString::number(childDisplayFd) });
    m_process->setProcessChannelMode(QProcess::ForwardedErrorChannel);

    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("WAYLAND_SOCKET"), QString::number(childWaylandFd));
    environment.remove(QStringLiteral("DISPLAY"));
    m_process->setProcessEnvironment(environment);

    m_process->setChildProcessModifier([childWaylandFd, childWindowManagerFd, childDisplayFd] {
        inheritable(childWaylandFd);
        inheritable(childWindowManagerFd);
        inheritable(childDisplayFd);
    });

    auto *notifier = new QSocketNotifier(m_displayReadFd, QSocketNotifier::Read, this);
    connect(notifier, &QSocketNotifier::activated, this, [this, notifier] {
        notifier->setEnabled(false);
        handleDisplayReady();
    });

    connect(m_process, &QProcess::errorOccurred, this,
            [executable](QProcess::ProcessError error) { qWarning() << "Xwayland" << executable << error; });
    connect(m_process, &QProcess::finished, this, [](int code, QProcess::ExitStatus status) {
        qWarning() << "Xwayland exited" << code << status;
    });

    m_process->start();
    if (!m_process->waitForStarted(3000)) {
        qWarning() << "B.QS could not start Xwayland";
        return false;
    }

    // The child owns these now.
    ::close(childWaylandFd);
    ::close(childWindowManagerFd);
    ::close(childDisplayFd);
    return true;
}

QString XWaylandServer::display() const
{
    return m_display;
}

int XWaylandServer::windowManagerFd() const
{
    return m_windowManagerFd;
}

struct wl_client *XWaylandServer::client() const
{
    return m_client;
}

void XWaylandServer::handleDisplayReady()
{
    char buffer[16] = {};
    const ssize_t count = ::read(m_displayReadFd, buffer, sizeof(buffer) - 1);
    if (count <= 0) {
        qWarning() << "Xwayland reported no display number";
        return;
    }

    QByteArray number(buffer, int(count));
    m_display = QStringLiteral(":") + QString::fromLatin1(number.trimmed());
    qInfo().noquote() << "B.QS X11 display:" << m_display;
    emit ready();
}

} // namespace bqs::platform
