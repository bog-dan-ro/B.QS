#pragma once

#include "decorations/BeDecoration.hpp"

#include <QList>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QRegion>
#include <QSize>

class QWaylandXdgPopup;
class QWaylandXdgSurface;
class QWaylandXdgToplevel;

namespace bqs {

class SurfaceView;

namespace wm {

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

    void setOutputSize(const QSize &size);
    QSize outputSize() const;
    //! The area windows may be placed and zoomed into, i.e. minus the Deskbar.
    void setAvailableFrameRect(const QRect &rect);
    QRect availableFrameRect() const;

    Window *addToplevel(QWaylandXdgToplevel *toplevel);
    void removeWindow(Window *window);
    SurfaceView *addPopup(QWaylandXdgPopup *popup);
    void removePopup(SurfaceView *view);

    //! Bottom to top: the stacking order.
    const QList<Window *> &windows() const;
    //! Stable across raises, which is what a window list in the Deskbar needs.
    const QList<Window *> &windowsInCreationOrder() const;
    const QList<SurfaceView *> &popups() const;

    Window *activeWindow() const;
    void activate(Window *window);
    void raise(Window *window);

    Hit hitTest(const QPoint &position) const;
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

Q_SIGNALS:
    void damaged();
    void activeWindowChanged(Window *window);
    void windowListChanged();
    void keyboardFocusRequested(SurfaceView *view);

private:
    enum class Interaction { None, Move, Resize, Button };

    void beginMove(Window *window, const QPoint &position);
    void beginResize(Window *window, const QPoint &position, Qt::Edges edges);
    void updateMove(const QPoint &position);
    void updateResize(const QPoint &position);
    void finishInteraction();
    void placePendingWindows();
    void updatePopupPositions();
    SurfaceView *viewForXdgSurface(QWaylandXdgSurface *xdgSurface) const;
    QPoint constrainFramePosition(Window *window, const QPoint &clientTopLeft) const;

    const deco::Decoration *m_decoration = nullptr;
    QSize m_outputSize;
    QRect m_availableFrameRect;
    QRegion m_damage;
    QList<Window *> m_windows;
    QList<Window *> m_creationOrder;
    QList<SurfaceView *> m_popups;
    QPointer<Window> m_activeWindow;

    Interaction m_interaction = Interaction::None;
    QPointer<Window> m_grabWindow;
    QPoint m_grabOrigin;
    QRect m_grabRect;
    Qt::Edges m_grabEdges;
    deco::Region m_grabRegion = deco::Region::None;
    QPoint m_pointerPosition;
    qsizetype m_placementIndex = 0;
};

} // namespace wm
} // namespace bqs
