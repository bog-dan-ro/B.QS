#pragma once

#include "decorations/BeDecoration.hpp"

#include <QHash>
#include <QList>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QRegion>
#include <QSet>
#include <QSize>

#include <functional>

class QWaylandOutput;
class QWaylandSurface;
class QWaylandXdgPopup;
class QWaylandXdgSurface;
struct wl_client;

namespace bqs {

class SurfaceView;

namespace wm {

class ShellSurface;
class Window;

/*!
 * Stacking, focus, placement and interactive move/resize.
 *
 * The window manager consumes pointer events that land on compositor-owned
 * decoration and lets everything else through to the client. While it drives an
 * interactive move or resize it owns the window geometry outright: the frame
 * follows the pointer at frame rate and the client is reconfigured at most once
 * per composited frame.
 */
class WindowManager final : public QObject
{
    Q_OBJECT

public:
    struct Hit
    {
        Window *window = nullptr;
        SurfaceView *view = nullptr;
        deco::Region region = deco::Region::None;
    };

    explicit WindowManager(const deco::Decoration *decoration, QObject *parent = nullptr);

    /*!
     * The output every managed view belongs to.
     *
     * A view without an output receives no frame callbacks, and a client that
     * waits for one - Xwayland does - commits a single buffer and then stops.
     */
    void setOutput(QWaylandOutput *output);
    struct Output
    {
        QWaylandOutput *output = nullptr;
        QRect geometry;
        QRect available;
        bool operator==(const Output &) const = default;
    };
    void setOutputs(const QList<Output> &outputs, QWaylandOutput *primary);
    QRect outputGeometryAt(const QPoint &point) const;
    QRect availableFrameRectAt(const QPoint &point) const;
    void updateViewOutputs();
    void setOutputSize(const QSize &size);
    QSize outputSize() const;
    //! The area windows may be placed and zoomed into, i.e. minus the Deskbar.
    void setAvailableFrameRect(const QRect &rect);
    QRect availableFrameRect() const;

    /*!
     * Install the compositor's real modeset.
     *
     * An exclusive-fullscreen client is offered the mode it was sized for
     * before it asked; the requester answers whether the hardware took it.  An
     * empty size means the desktop mode.
     */
    void setOutputModeRequester(std::function<bool(const QSize &)> requester);

    //! Take ownership of \a shellSurface and manage it as a window.
    Window *addWindow(ShellSurface *shellSurface);
    void removeWindow(Window *window);
    SurfaceView *addPopup(QWaylandXdgPopup *popup);
    /*!
     * A surface that places itself and carries no frame.
     *
     * X11 override-redirect windows - menus, tooltips, drag icons - work this
     * way: the client has already decided where they go.
     */
    SurfaceView *addUnmanagedSurface(QWaylandSurface *surface, const QPoint &position);
    void setUnmanagedPosition(SurfaceView *view, const QPoint &position);
    void removePopup(SurfaceView *view);
    //! The picture that goes with the pointer in a drag, above everything. Null for none.
    void setDragIcon(QWaylandSurface *surface, const QPoint &pointer = {});
    void moveDragIcon(const QPoint &pointer);
    SurfaceView *dragIcon() const;

    //! Bottom to top: the stacking order.
    const QList<Window *> &windows() const;
    //! Stable across raises, which is what a window list in the Deskbar needs.
    const QList<Window *> &windowsInCreationOrder() const;
    const QList<SurfaceView *> &popups() const;

    Window *activeWindow() const;
    void activate(Window *window);
    bool cycleWindows(bool reverse);
    void endWindowCycle();
    bool activateMinimizedForProcess(qint64 processId);
    void setMinimized(Window *window, bool minimized);
    void raise(Window *window);

    Window *windowForSurface(const QWaylandSurface *surface) const;
    Window *parentOf(const Window *window) const;
    bool isDescendantOf(const Window *window, const Window *ancestor) const;
    QList<Window *> transientDescendants(const Window *window) const;
    Window *findModalChild(const Window *window) const;

    //! What is at \a position, not counting \a ignored.
    Hit hitTest(const QPoint &position, const Window *ignored = nullptr) const;
    //! Record the popup grab QtWaylandCompositor does not expose publicly.
    void registerPopupGrab(wl_client *client);
    /*!
     * Dismiss an xdg popup grab when \a position targets another client or the
     * compositor itself. Returns true when the press must be swallowed.
     */
    bool dismissPopupGrabAt(const QPoint &position, bool compositorTarget = false);
    Qt::CursorShape cursorShape(const QPoint &position) const;

    bool isInteracting() const;
    bool pointerPress(const QPoint &position, Qt::MouseButton button);
    bool pointerMove(const QPoint &position);
    bool pointerRelease(const QPoint &position, Qt::MouseButton button);
    void cancelInteraction();

    //! Placement, popup follow-up and configure flushing, once per frame.
    void updateForFrame();
    //! The output region the windows and popups have dirtied, cleared as read.
    QRegion takeDamage();

    bool hasFullscreenWindow() const;

Q_SIGNALS:
    void damaged();
    void activeWindowChanged(Window *window);
    void windowListChanged();
    void keyboardFocusRequested(SurfaceView *view);
    void fullscreenChanged(bool active);

private:
    //! Grant or withdraw exclusive fullscreen, setting the hardware mode first.
    void applyFullscreen(Window *window, bool fullscreen);
    void updateFullscreenState();

    enum class Interaction { None, Move, Resize, Button };

    void beginMove(Window *window, const QPoint &position);
    void focusWindow(Window *window);
    void mapWindow(Window *window);
    void unmapWindow(Window *window, bool removing = false);
    void beginResize(Window *window, const QPoint &position, Qt::Edges edges);
    void updateMove(const QPoint &position);
    void updateResize(const QPoint &position);
    void finishInteraction();
    void placePendingWindows();
    void updatePopupPositions();
    void ensureWindowReachable(Window *window);
    SurfaceView *viewForXdgSurface(QWaylandXdgSurface *xdgSurface) const;
    QPoint constrainFramePosition(Window *window, const QPoint &clientTopLeft) const;

    const deco::Decoration *m_decoration = nullptr;
    QWaylandOutput *m_output = nullptr;
    QList<Output> m_outputs;
    QHash<SurfaceView *, QSet<QWaylandOutput *>> m_extraOutputs;
    QHash<SurfaceView *, int> m_preferredScales;
    std::function<bool(const QSize &)> m_outputModeRequester;
    QSize m_outputSize;
    QRect m_availableFrameRect;
    QRegion m_damage;
    QList<Window *> m_windows;
    QList<Window *> m_creationOrder;
    QList<Window *> m_focusOrder;
    //! Freeze the focus order for the duration of one Alt+Tab gesture.
    QList<Window *> m_windowCycle;
    QSet<Window *> m_knownWindows;
    //! Last frame geometry that reached the compositor, retained across role teardown.
    QHash<Window *, QRect> m_paintedFrames;
    /*
     * QPointer, not a raw pointer: QtWaylandCompositor deletes the
     * QWaylandXdgPopup as soon as the client destroys the xdg_popup role
     * (QWaylandXdgPopupPrivate::xdg_popup_destroy_resource), and the client
     * may keep the wl_surface alive afterwards -- Qt clients do, to reuse it.
     */
    QHash<SurfaceView *, QPointer<QWaylandXdgPopup>> m_popupShells;
    QSet<SurfaceView *> m_popupGrabs;
    QList<SurfaceView *> m_popups;
    QPointer<SurfaceView> m_dragIcon;
    //! Where the icon is, seen from the pointer.
    QPoint m_dragIconOffset;
    QPointer<Window> m_activeWindow;

    Interaction m_interaction = Interaction::None;
    QPointer<Window> m_grabWindow;
    QPoint m_grabOrigin;
    QRect m_grabRect;
    Qt::Edges m_grabEdges;
    deco::Region m_grabRegion = deco::Region::None;
    QPoint m_pointerPosition;
    qsizetype m_placementIndex = 0;
    bool m_fullscreenActive = false;
};

} // namespace wm
} // namespace bqs
