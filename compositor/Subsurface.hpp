#pragma once

class QWaylandCompositor;
class QWaylandCompositorPrivate;

namespace bqs {

QWaylandCompositorPrivate &createSubsurfaceCompositorPrivate(QWaylandCompositor *compositor);

} // namespace bqs
