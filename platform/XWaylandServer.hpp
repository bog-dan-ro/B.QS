#pragma once

#include <QObject>
#include <QString>

struct wl_client;
class QProcess;
class QWaylandCompositor;

namespace bqs::platform {

/*!
 * Starts and owns the Xwayland process.
 *
 * Xwayland is a Wayland client that happens to serve X11. B.QS gives it three
 * things: one end of a socket pair to speak Wayland on, one end of another to
 * accept a window manager on, and a pipe to report the X display number it
 * settled on. Nothing about X11 is visible to the rest of the compositor beyond
 * the display string that launched clients are told about.
 */
class XWaylandServer : public QObject
{
    Q_OBJECT

public:
    explicit XWaylandServer(QWaylandCompositor *compositor, QObject *parent = nullptr);
    ~XWaylandServer() override;

    bool start();

    //! ":1" and so on, once Xwayland has reported a display; empty before that.
    QString display() const;
    //! The X11 window manager connection, for the XWM to take over.
    int windowManagerFd() const;
    //! Xwayland's Wayland client, so its surfaces can be told apart.
    struct wl_client *client() const;

Q_SIGNALS:
    //! The display number is known and the window manager socket is usable.
    void ready();

private:
    void handleDisplayReady();

    QWaylandCompositor *m_compositor = nullptr;
    QProcess *m_process = nullptr;
    struct wl_client *m_client = nullptr;
    QString m_display;
    int m_windowManagerFd = -1;
    int m_displayReadFd = -1;
};

} // namespace bqs::platform
