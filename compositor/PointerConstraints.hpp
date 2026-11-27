#pragma once

#include <QPointF>
#include <QtGlobal>

#include <memory>

class QWaylandCompositor;
class QWaylandSurface;

namespace bqs {

/*!
 * Relative-pointer and pointer-constraints support for native Wayland games.
 *
 * B.QS has one seat.  A locked pointer keeps its compositor position fixed,
 * while every physical mouse event continues to reach the focused client as
 * an unclipped relative-motion event.
 */
class PointerConstraints
{
public:
    explicit PointerConstraints(QWaylandCompositor *compositor);
    ~PointerConstraints();

    //! Send one physical motion event; true when absolute motion is locked.
    bool sendRelativeMotion(QWaylandSurface *focus, const QPointF &delta,
                            const QPointF &unaccelerated, quint64 timeUsec);

    //! True while an active pointer lock holds the compositor pointer still over \a surface.
    bool isLocked(const QWaylandSurface *surface) const;

private:
    class Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace bqs
