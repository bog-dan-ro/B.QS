#pragma once

class QWaylandCompositor;
class QWaylandCompositorPrivate;

namespace bqs {

QWaylandCompositorPrivate &createSubsurfaceCompositorPrivate(QWaylandCompositor *compositor);
//! Withdraw Qt's wl_data_device_manager from a \a compositor made with the above.
void removeQtDataDeviceManager(QWaylandCompositor *compositor);

} // namespace bqs
