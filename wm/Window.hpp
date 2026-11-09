#pragma once

#include "decorations/BeDecoration.hpp"
#include "wm/ShellSurface.hpp"

#include <QImage>
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QRegion>

namespace bqs {

class SurfaceView;

namespace wm {

/*!
 * A managed window: its placement, its decoration state and the configure
 * bookkeeping needed to keep the client in step with the frame.
 *
 * Whether the client speaks xdg-shell or X11 through XWayland is the
 * ShellSurface's business, not this class's.
 *
 * The window manager owns the window's size while the user drags a border, and
 * the client owns it the rest of the time. That is the whole reason a window
 * carries both a target size (what the frame draws right now) and the size the
 * client has actually committed.
 */
class Window final : public QObject
{
    Q_OBJECT

public:
    Window(ShellSurface *shellSurface, const deco::Decoration *decoration, QObject *parent = nullptr);

    SurfaceView *view() const;
    ShellSurface *shellSurface() const;
    QString title() const;
    QString applicationId() const;
    qint64 processId() const;

    QPoint position() const;
    void setPosition(const QPoint &position);
    //! Move the window and its saved normal geometry with a relocated display.
    void translateForOutput(const QPoint &delta);

    //! The size the frame is drawn at; equal to the committed size when idle.
    QSize size() const;
    //! The size the client has actually committed.
    QSize committedSize() const;

    QRect clientRect() const;
    QRect frameRect() const;
    //! The frame without the tab strip: everything the decoration fills.
    QRect bodyRect() const;
    QRect tabRect() const;

    bool isActive() const;
    void setActive(bool active);

    bool isMaximized() const;
    void updateMaximizedGeometry(const QRect &availableFrameRect);
    void setMaximized(bool maximized, const QRect &availableFrameRect);

    bool isFullscreen() const;
    bool isDecorated() const;

    /*!
     * A fullscreen request that arrived before the client had committed a size.
     *
     * It cannot be answered then: the size the client had before it asked is
     * what names the hardware mode, and until the first commit there is no such
     * size.  Granting fullscreen anyway hands it the CURRENT output, which SDL
     * then adopts for good -- so the request is remembered and applied when the
     * window maps.
     */
    bool isFullscreenPending() const;
    void setFullscreenPending(bool pending);
    /*!
     * Give the window the whole output, or give it back what it had.
     *
     * A fullscreen window has no decoration at all -- no border, no tab -- so
     * frameRect(), bodyRect() and tabRect() collapse onto clientRect(), and the
     * compositor can then prove that one opaque buffer covers the output and
     * draw nothing else for that frame.
     */
    void setFullscreen(bool fullscreen, const QRect &outputRect);

    bool isMinimized() const;
    void setMinimized(bool minimized);

    bool isInteractive() const;
    void setInteractive(bool interactive, Qt::Edges resizeEdges = {});

    /*!
     * Where the buffer the client has actually committed is presented.
     *
     * While the user drags a border the frame already has its new geometry but
     * the client may still be painting the previous size, so the stale buffer is
     * pinned to the edges the drag is not moving.
     *
     * A fullscreen surface smaller than the output is centred on it, which is
     * what xdg_toplevel.set_fullscreen asks of the compositor; the compositor
     * fills the rest.
     */
    QRect presentationRect() const;
    //! Output position of the committed surface's origin.
    QPoint surfaceOrigin() const;

    QSize constrainClientSize(const QSize &size) const;
    void setTargetSize(const QSize &size);

    //! Push a configure to the client if anything the client cares about moved.
    void flushConfigure();
    //! Force the next flushConfigure() to answer the client even if nothing changed.
    void requestConfigure();

    bool isPlaced() const;
    void markPlaced();

    deco::Region pressedRegion() const;
    void setPressedRegion(deco::Region region);

    const QImage &tabImage(qreal devicePixelRatio);
    quint64 tabRevision() const;

    void sendClose();

    /*!
     * The output region this window has dirtied since the last frame.
     *
     * Damage is pulled rather than pushed: the signals only say that something
     * changed, and the compositor collects the regions when it composites, so a
     * commit and a move in the same iteration cannot be attributed to the wrong
     * frame.
     */
    QRegion takeDamage();

Q_SIGNALS:
    void damaged();
    void titleChanged();
    void applicationIdChanged();

private:
    void adoptCommittedSize();
    void invalidateTab();
    //! Put the view, which input and popups follow, where the surface is shown.
    void syncViewPosition();

    ShellSurface *m_shellSurface = nullptr;
    const deco::Decoration *m_decoration = nullptr;
    SurfaceView *m_view = nullptr;

    QPoint m_position;
    QSize m_size;
    QRect m_restoreRect;
    // Fullscreen keeps its own restore geometry: a window may be maximized
    // first and has to come back to the maximized frame, not to the geometry
    // maximising had already saved.
    QRect m_fullscreenRestoreRect;
    //! Where the last syncViewPosition() found a fullscreen surface.
    QRect m_fullscreenPresentation;

    bool m_active = false;
    bool m_placed = false;
    bool m_maximized = false;
    bool m_fullscreen = false;
    bool m_fullscreenPending = false;
    bool m_minimized = false;
    bool m_interactive = false;
    Qt::Edges m_resizeEdges;

    deco::Region m_pressedRegion = deco::Region::None;

    QRegion m_frameDamage;
    QRegion m_contentDamage;
    bool m_committed = false;

    // Large interactive resizes can saturate both the client and compositor
    // with full-buffer repaints. Keep the frame following the pointer while
    // limiting how often the client is asked for a new buffer.
    QElapsedTimer m_lastInteractiveConfigure;
    QSize m_lastConfiguredSize;
    bool m_configureSent = false;
    bool m_forceConfigure = false;
    bool m_lastConfiguredActive = false;
    bool m_lastConfiguredMaximized = false;
    bool m_lastConfiguredFullscreen = false;
    bool m_lastConfiguredInteractive = false;

    // tabRect() is asked for several times a frame - occlusion, damage and the
    // draw itself - and each answer costs a title measurement.
    mutable QRect m_tabRect;
    mutable QRect m_tabRectClient;
    mutable QString m_tabRectTitle;

    QImage m_tabImage;
    quint64 m_tabRevision = 0;
    QString m_tabTitle;
    QSize m_tabSize;
    qreal m_tabDevicePixelRatio = 0.0;
    bool m_tabActive = false;
    deco::Region m_tabPressedRegion = deco::Region::None;
};

} // namespace wm
} // namespace bqs
