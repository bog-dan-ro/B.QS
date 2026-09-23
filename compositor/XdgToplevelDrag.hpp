#pragma once

#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QWaylandCompositorExtension>

#include "qwayland-server-xdg-toplevel-drag-v1.h"

class QWaylandXdgToplevel;

namespace bqs {

class XdgToplevelDragManager;

/*!
 * An active toplevel drag operation as specified by xdg-toplevel-drag-v1.
 */
class XdgToplevelDrag : public QObject, public QtWaylandServer::xdg_toplevel_drag_v1
{
    Q_OBJECT

public:
    XdgToplevelDrag(struct ::wl_client *client, uint32_t id, int version,
                    struct ::wl_resource *dataSource, XdgToplevelDragManager *manager);
    ~XdgToplevelDrag() override;

    struct ::wl_resource *dataSourceResource() const { return m_dataSource; }
    QWaylandXdgToplevel *toplevel() const { return m_toplevel; }
    QPoint offset() const { return m_offset; }

    void completeDropOnDesktop();

protected:
    void xdg_toplevel_drag_v1_destroy(Resource *resource) override;
    void xdg_toplevel_drag_v1_destroy_resource(Resource *resource) override;
    void xdg_toplevel_drag_v1_attach(Resource *resource, struct ::wl_resource *toplevel,
                                     int32_t x_offset, int32_t y_offset) override;

private:
    struct ::wl_resource *m_dataSource = nullptr;
    XdgToplevelDragManager *m_manager = nullptr;
    QPointer<QWaylandXdgToplevel> m_toplevel;
    QPoint m_offset;
};

/*!
 * Compositor global extension for xdg_toplevel_drag_manager_v1.
 * Allows clients such as Qt 6 to move toolbars, dock widgets, and tabs during
 * drag-and-drop operations.
 */
class XdgToplevelDragManager : public QWaylandCompositorExtensionTemplate<XdgToplevelDragManager>,
                               public QtWaylandServer::xdg_toplevel_drag_manager_v1
{
    Q_OBJECT

public:
    explicit XdgToplevelDragManager(QWaylandCompositor *compositor);
    ~XdgToplevelDragManager() override;

    void initialize() override;

    static const struct wl_interface *interface();
    static QByteArray interfaceName();

    XdgToplevelDrag *activeDrag() const { return m_activeDrag; }

Q_SIGNALS:
    void dragStarted(XdgToplevelDrag *drag);
    void toplevelAttached(QWaylandXdgToplevel *toplevel, const QPoint &offset);
    void dragEnded();

protected:
    void xdg_toplevel_drag_manager_v1_destroy(Resource *resource) override;
    void xdg_toplevel_drag_manager_v1_get_xdg_toplevel_drag(Resource *resource, uint32_t id,
                                                            struct ::wl_resource *data_source) override;

private:
    friend class XdgToplevelDrag;
    void setActiveDrag(XdgToplevelDrag *drag);

    QPointer<XdgToplevelDrag> m_activeDrag;
};

} // namespace bqs
