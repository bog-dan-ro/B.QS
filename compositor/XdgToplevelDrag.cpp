#include "compositor/XdgToplevelDrag.hpp"

#include <QWaylandCompositor>
#include <QWaylandSurface>
#include <QWaylandXdgToplevel>

#include <wayland-server-core.h>
#include <wayland-server-protocol.h>

#include <QWaylandXdgSurface>

namespace bqs {

XdgToplevelDrag::XdgToplevelDrag(struct ::wl_client *client, uint32_t id, int version,
                                 struct ::wl_resource *dataSource, XdgToplevelDragManager *manager)
    : QtWaylandServer::xdg_toplevel_drag_v1(client, id, version)
    , m_dataSource(dataSource)
    , m_manager(manager)
{
}

XdgToplevelDrag::~XdgToplevelDrag()
{
    if (m_manager) {
        if (m_manager->activeDrag() == this)
            m_manager->setActiveDrag(nullptr);
        emit m_manager->dragEnded();
    }
}

void XdgToplevelDrag::completeDropOnDesktop()
{
    if (m_dataSource) {
        if (wl_resource_get_version(m_dataSource) >= WL_DATA_SOURCE_DND_DROP_PERFORMED_SINCE_VERSION) {
            wl_data_source_send_dnd_drop_performed(m_dataSource);
            wl_data_source_send_dnd_finished(m_dataSource);
        } else {
            wl_data_source_send_cancelled(m_dataSource);
        }
    }
}

void XdgToplevelDrag::xdg_toplevel_drag_v1_destroy(Resource *resource)
{
    wl_resource_destroy(resource->handle);
}

void XdgToplevelDrag::xdg_toplevel_drag_v1_destroy_resource(Resource *resource)
{
    Q_UNUSED(resource);
    delete this;
}

void XdgToplevelDrag::xdg_toplevel_drag_v1_attach(Resource *resource, struct ::wl_resource *toplevel,
                                                 int32_t x_offset, int32_t y_offset)
{
    Q_UNUSED(resource);
    auto *xdgToplevel = toplevel ? QWaylandXdgToplevel::fromResource(toplevel) : nullptr;
    m_toplevel = xdgToplevel;
    m_offset = QPoint(x_offset, y_offset);

    if (xdgToplevel) {
        connect(xdgToplevel, &QObject::destroyed, this, [this] {
            if (m_manager)
                emit m_manager->dragEnded();
        });
        if (xdgToplevel->xdgSurface() && xdgToplevel->xdgSurface()->surface()) {
            connect(xdgToplevel->xdgSurface()->surface(), &QObject::destroyed, this, [this] {
                if (m_manager)
                    emit m_manager->dragEnded();
            });
        }
    }

    if (m_manager)
        emit m_manager->toplevelAttached(xdgToplevel, m_offset);
}

XdgToplevelDragManager::XdgToplevelDragManager(QWaylandCompositor *compositor)
    : QWaylandCompositorExtensionTemplate<XdgToplevelDragManager>(compositor)
{
}

XdgToplevelDragManager::~XdgToplevelDragManager() = default;

void XdgToplevelDragManager::initialize()
{
    QWaylandCompositorExtensionTemplate::initialize();

    auto *compositor = static_cast<QWaylandCompositor *>(extensionContainer());
    if (!compositor) {
        qWarning() << "XdgToplevelDragManager needs a compositor to attach to";
        return;
    }
    init(compositor->display(), 1);
}

const struct wl_interface *XdgToplevelDragManager::interface()
{
    return QtWaylandServer::xdg_toplevel_drag_manager_v1::interface();
}

QByteArray XdgToplevelDragManager::interfaceName()
{
    return QByteArrayLiteral("xdg_toplevel_drag_manager_v1");
}

void XdgToplevelDragManager::xdg_toplevel_drag_manager_v1_destroy(Resource *resource)
{
    wl_resource_destroy(resource->handle);
}

void XdgToplevelDragManager::xdg_toplevel_drag_manager_v1_get_xdg_toplevel_drag(Resource *resource, uint32_t id,
                                                                                struct ::wl_resource *data_source)
{
    auto *drag = new XdgToplevelDrag(resource->client(), id, std::min(resource->version(), 1), data_source, this);
    setActiveDrag(drag);
    Q_EMIT dragStarted(drag);
}

void XdgToplevelDragManager::setActiveDrag(XdgToplevelDrag *drag)
{
    m_activeDrag = drag;
}

} // namespace bqs
