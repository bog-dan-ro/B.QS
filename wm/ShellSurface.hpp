#pragma once

#include <QObject>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>

class QWaylandSurface;
class QWaylandOutput;

namespace bqs::wm {

/*!
 * Everything the window manager needs from the protocol that owns a window.
 *
 * A managed window is not necessarily an xdg-shell toplevel: an X11 client
 * reaches B.QS through XWayland, where the geometry, the title and the close
 * request travel over X11 rather than Wayland. The window manager talks to this
 * interface so that its stacking, focus, placement and interactive resize are
 * the same for both, and so that neither protocol's vocabulary leaks into it.
 */
class ShellSurface : public QObject
{
    Q_OBJECT

public:
    explicit ShellSurface(QObject *parent = nullptr) : QObject(parent) { }

    virtual QWaylandSurface *surface() const = 0;
    virtual QString title() const = 0;
    virtual QString applicationId() const { return {}; }
    virtual qint64 processId() const { return 0; }
    //! Whether the role currently has a buffer and belongs in the visible window stack.
    virtual bool isMapped() const { return true; }
    //! The visible window inside the committed surface.
    virtual QRect windowGeometry() const = 0;
    virtual QSize minimumSize() const { return {}; }
    virtual QSize maximumSize() const { return {}; }
    //! The Wayland surface of the parent window, if this is a transient child.
    virtual QWaylandSurface *parentSurface() const { return nullptr; }
    //! The parent shell surface, if directly known.
    virtual ShellSurface *parentShellSurface() const { return nullptr; }
    //! Whether this window is modal to its parent or application.
    virtual bool isModal() const { return false; }
    //! Whether the window manager should provide frame decorations.
    virtual bool isDecorated() const { return true; }
    virtual QWaylandOutput *requestedFullscreenOutput() const { return nullptr; }

    /*!
     * Tell the client which geometry and state the window manager decided on.
     *
     * An implementation is expected to drop a configure that would say nothing
     * new, so this can be called every frame.
     */
    virtual void configure(const QSize &size, bool active, bool maximized, bool fullscreen,
                           bool resizing) = 0;
    /*!
     * Make the next configure go out even if it says nothing new.
     *
     * A request the window manager declines still has to be answered with a
     * configure.
     */
    virtual void forceNextConfigure() { }
    /*!
     * Where the window manager put the window.
     *
     * A Wayland client is not told its position and ignores this; an X11 client
     * is entitled to know, and menus place themselves relative to it.
     */
    virtual void setWindowPosition(const QPoint &position) { Q_UNUSED(position); }
    //! Reflect a compositor-side minimise/restore decision in the client protocol.
    virtual void setMinimized(bool minimized) { Q_UNUSED(minimized); }
    virtual void requestClose() = 0;

Q_SIGNALS:
    void titleChanged();
    void applicationIdChanged();
    void mappedChanged(bool mapped);
    //! The shell role was destroyed even if its underlying wl_surface remains alive.
    void closed();
    void windowGeometryChanged();
    void parentSurfaceChanged();
    void modalChanged();
    void decorationChanged();
    //! The client asked for an interactive move or resize itself.
    void moveRequested();
    void resizeRequested(Qt::Edges edges);
    void maximizeRequested(bool maximized);
    void minimizeRequested();
    void fullscreenRequested(bool fullscreen);
    //! A state request the window manager does not implement, answered with a plain configure.
    void stateRequestUnhandled();
};

} // namespace bqs::wm
