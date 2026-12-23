#pragma once

#include "compositor/Drag.hpp"
#include "compositor/Selection.hpp"

#include <QtWaylandCompositor/private/qwayland-server-wayland.h>

#include <memory>

class QWaylandCompositor;

namespace bqs {

/*!
 * The clipboard, and the drags of B.QS's one seat.
 *
 * This is wl_data_device in place of QtWayland's, which loses what a GTK 3
 * application copies (see Selection), talks to only one of a client's data
 * devices, knows nothing of copying and moving, and has no way to offer data
 * that the compositor would have to fetch first - which is what anything copied
 * in an X11 application is.
 */
class DataDevice final : public Selection, public QtWaylandServer::wl_data_device
{
    Q_OBJECT

public:
    //! Takes the place of QtWayland's data device, so before any client connects.
    explicit DataDevice(QWaylandCompositor *compositor);
    ~DataDevice() override;

    //! Tell the client of \a surface that \a drag is over it at \a position.
    DragTarget *enterDrag(const Drag *drag, QWaylandSurface *surface, const QPointF &position);

Q_SIGNALS:
    //! A client wants to drag from \a origin. Refuse with Drag::cancel().
    void dragRequested(Drag *drag, QWaylandSurface *origin);

protected:
    void sendSelection(wl_client *client) override;
    void data_device_start_drag(Resource *resource, wl_resource *source, wl_resource *origin, wl_resource *icon,
                                uint32_t serial) override;
    void data_device_set_selection(Resource *resource, wl_resource *source, uint32_t serial) override;
    void data_device_release(Resource *resource) override;
    void data_device_destroy_resource(Resource *resource) override;

private:
    class Manager;
    class Target;

    void addClientDevice(wl_client *client, uint32_t id, int version);
    void sendSelection(Resource *resource);

    QWaylandCompositor *m_compositor = nullptr;
    std::unique_ptr<Manager> m_manager;
    //! Those that still use a device.
    QList<Target *> m_targets;
};

} // namespace bqs
