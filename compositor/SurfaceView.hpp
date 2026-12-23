#pragma once

#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QRegion>
#include <QWaylandView>

#include <optional>

namespace bqs {

class SurfaceState;

/*!
 * A single Wayland surface placed on the B.QS output.
 *
 * Positions are expressed in the coordinate system of the window geometry, not
 * of the raw surface: a client may commit a surface that is larger than its
 * visible window (drop shadows, subsurface slack), and the window manager only
 * ever places and decorates the window geometry. Whoever owns the view pushes
 * that geometry in, because where it comes from - xdg-shell, X11 through
 * XWayland, or just the surface size - is not the view's business.
 */
class SurfaceView final : public QWaylandView
{
    Q_OBJECT

public:
    explicit SurfaceView(QWaylandSurface *surface, QObject *parent = nullptr);

    void setWindowGeometry(const QRect &geometry);
    //! Size of the window geometry, i.e. the size B.QS decorates.
    QSize windowSize() const;
    //! Offset of the window geometry inside the committed surface.
    QPoint windowOffset() const;

    void setWindowPosition(const QPoint &position);
    QPoint windowPosition() const;
    QRect windowRect() const;

    //! Where the complete committed surface lands on the output.
    QRect surfaceRect() const;

    void setSubsurfacePosition(QWaylandSurface *parent, const QPoint &position);
    //! The mapped tree in back-to-front order, or empty for a standalone view.
    QList<SurfaceView *> subsurfaceTree();
    QRect subsurfaceBounds() const { return m_subsurfaceBounds; }
    void updateSubsurfaceBounds();
    SurfaceView *inputViewAt(const QPoint &outputPosition);
    //! The pointer goes through to what is below, whatever the surface says.
    void setInputTransparent(bool transparent) { m_inputTransparent = transparent; }

    QPoint mapToSurface(const QPoint &outputPosition) const;
    bool hasContent() const;
    /*!
     * True when wp_viewport scales or crops the surface.
     *
     * The surface's damage cannot be trusted then.  QtWayland treats buffer
     * damage at buffer scale 1 as already in surface coordinates
     * (QWaylandSurfacePrivate's commit; QTBUG-85461), so a 1280x1024 buffer
     * shown at 1350x1080 reports damage that misses the right and bottom of
     * what changed.
     */
    bool isViewportScaled() const;
    static bool isViewportScaled(const QSize &bufferSize, int bufferScale, const QRectF &source,
                                 const QSize &destination);
    /*!
     * The buffer pixels shown one to one, or an empty rectangle when the
     * buffer is resampled. A plain wp_viewport crop is still one to one.
     */
    QRect unscaledSource() const;
    /*!
     * True when the client declared the whole surface opaque with
     * wl_surface.set_opaque_region.
     *
     * That declaration is what makes a buffer's alpha channel meaningless: SDL
     * sets it for every non-transparent window, and games then leave junk in
     * alpha -- Quake II writes it wherever it blends a translucent texture, so
     * the windows behind showed through the game.  An opaque surface is drawn
     * without blending.
     */
    bool declaredOpaque() const;
    QRegion declaredOpaqueRegion() const;
    /*!
     * True only when the surface is provably opaque: declared so by the client
     * (declaredOpaque()), or its current buffer has no alpha. It is used for
     * occlusion, where claiming too little only costs a little fill.
     */
    bool isOpaque();
    bool takePendingCommit();
    bool acceptsInputAt(const QPoint &outputPosition) const;

    /*!
     * Damage is accumulated across every commit that advance() has not latched
     * yet, and currentDamage() returns that union.
     *
     * QWaylandView keeps only the damage of the LAST commit: bufferCommitted()
     * assigns it (QRegion::operator=, verified in the Qt 6.10.2 library), and
     * advance() copies that one region. A client that commits twice between
     * two compositor frames - a menu hover, a list filling in, a terminal
     * redrawing in bursts - then has its first commit's changes never uploaded,
     * because the renderer updates its texture from the latched buffer only
     * inside the damage. They stayed on screen stale until something else
     * happened to damage them.
     */
    void bufferCommitted(const QWaylandBufferRef &buffer, const QRegion &damage) override;
    bool advance() override;
    QRegion currentDamage() override;
    /*!
     * The same union in buffer pixels, and what it changes on the surface.
     *
     * QtWayland clips buffer damage to the surface size before anyone sees it,
     * so the damage of a cropped buffer loses whatever lies past that size in
     * the buffer. These come from the client's requests instead. Without
     * usable damage they are the whole buffer and the whole surface.
     */
    QRegion currentBufferDamage();
    QRegion currentSurfaceDamage();
    quint64 id() const { return m_id; }
    quint64 bufferRevision() const { return m_bufferRevision; }

Q_SIGNALS:
    void subsurfaceBoundsChanged();

private:
    friend class SurfaceState;

    QPoint surfaceOrigin() const;
    static SurfaceState *subsurfaceStateFor(QWaylandSurface *surface);
    SurfaceState *const m_subsurfaceState;
    QPointer<QWaylandSurface> m_subsurfaceParent;
    QPoint m_subsurfacePosition;
    QRect m_subsurfaceBounds;
    bool m_inputTransparent = false;
    QRect m_windowGeometry;
    QPoint m_windowPosition;
    bool m_subsurfaceBufferUnchanged = false;
    bool m_hasPendingCommit = false;
    //! Every commit's damage since the last buffer advance() latched.
    QRegion m_pendingDamage;
    //! What the latched buffer changed relative to the one latched before it.
    QRegion m_latchedDamage;
    struct RequestedDamage {
        QRegion surface;
        QRegion buffer;
    };
    //! The client's own damage requests, set while its commit is applied.
    std::optional<RequestedDamage> m_requestedDamage;
    QRegion m_pendingBufferDamage;
    QRegion m_latchedBufferDamage;
    const quint64 m_id;
    quint64 m_bufferRevision = 0;
};

} // namespace bqs
