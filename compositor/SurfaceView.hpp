#pragma once

#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QWaylandView>

class QWaylandXdgPopup;
class QWaylandXdgSurface;
class QWaylandXdgToplevel;

namespace bqs {

/*!
 * A single xdg-shell surface placed on the B.QS output.
 *
 * Positions are expressed in the coordinate system of the window geometry the
 * client advertises, not of the raw surface: a client may commit a surface that
 * is larger than its visible window (drop shadows, subsurface slack), and the
 * window manager only ever places and decorates the window geometry.
 */
class SurfaceView final : public QWaylandView
{
    Q_OBJECT

public:
    explicit SurfaceView(QWaylandXdgToplevel *toplevel, QObject *parent = nullptr);
    explicit SurfaceView(QWaylandXdgPopup *popup, QObject *parent = nullptr);

    QWaylandXdgSurface *xdgSurface() const;
    QWaylandXdgPopup *popup() const;
    bool isPopup() const;

    //! Size of the client's window geometry, i.e. the size B.QS decorates.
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
    bool acceptsInputAt(const QPoint &outputPosition) const;

private:
    QPointer<QWaylandXdgSurface> m_xdgSurface;
    QPointer<QWaylandXdgPopup> m_popup;
    QPoint m_windowPosition;
};

} // namespace bqs
