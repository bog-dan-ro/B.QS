#pragma once

#include "compositor/Selection.hpp"

#include <QPointer>

#include <QtWaylandCompositor/private/qwayland-server-wayland.h>

#include <memory>

class QWaylandCompositor;
class QWaylandSurface;

namespace bqs {

/*!
 * The clipboard, and the drags of B.QS's one seat.
 *
 * This is wl_data_device in place of QtWayland's, which loses what a GTK 3
 * application copies (see Selection), talks to only one of a client's data
 * devices, and has no way to offer data that the compositor would have to fetch
 * first - which is what anything copied in an X11 application is.
 */
class DataDevice final : public Selection, public QtWaylandServer::wl_data_device
{
    Q_OBJECT

public:
    //! Takes the place of QtWayland's data device, so before any client connects.
    explicit DataDevice(QWaylandCompositor *compositor);
    ~DataDevice() override;

    //! Qt's QWaylandDrag, on this data device.
    void dragMove(QWaylandSurface *target, const QPointF &position);
    void drop();
    void cancelDrag();

protected:
    void sendSelection(wl_client *client) override;
    void data_device_start_drag(Resource *resource, wl_resource *source, wl_resource *origin, wl_resource *icon,
                                uint32_t serial) override;
    void data_device_set_selection(Resource *resource, wl_resource *source, uint32_t serial) override;
    void data_device_release(Resource *resource) override;
    void data_device_destroy_resource(Resource *resource) override;

private:
    class Manager;

    void addClientDevice(wl_client *client, uint32_t id, int version);
    void sendSelection(Resource *resource);
    void setDragFocus(QWaylandSurface *surface, const QPointF &position);

    QWaylandCompositor *m_compositor = nullptr;
    std::unique_ptr<Manager> m_manager;

    QPointer<SelectionSource> m_dragSource;
    wl_client *m_dragClient = nullptr;
    QPointer<QWaylandSurface> m_dragFocus;
    QList<Resource *> m_dragTargets;
};

} // namespace bqs
