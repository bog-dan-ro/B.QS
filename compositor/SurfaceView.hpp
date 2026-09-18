#pragma once

#include <QPoint>
#include <QRect>
#include <QWaylandView>

namespace bqs {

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

    QPoint mapToSurface(const QPoint &outputPosition) const;
    bool hasContent() const;
    /*!
     * True only when the client's current buffer provably has no alpha.
     *
     * Wayland's opaque region is not exposed by the Qt compositor API, so B.QS
     * infers opacity from the buffer format instead. It is used for occlusion,
     * where claiming too little only costs a little fill.
     */
    bool isOpaque();
    bool acceptsInputAt(const QPoint &outputPosition) const;

private:
    QRect m_windowGeometry;
    QPoint m_windowPosition;
};

} // namespace bqs
