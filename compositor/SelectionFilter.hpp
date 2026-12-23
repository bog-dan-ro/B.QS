#pragma once

#include <QWaylandDestroyListener>

#include <QtWaylandCompositor/private/qwayland-server-wayland.h>

namespace bqs {

/*!
 * Keeps what a GTK 3 application copies on the clipboard.
 *
 * For one copy GTK 3 calls wl_data_device.set_selection twice with the same
 * source. QtWayland cancels the source it has before it takes the new one, and
 * does not notice that they are one: the client is told that its selection was
 * replaced, destroys the source, and nothing is left to paste. The second
 * request changes nothing, so it must not reach QtWayland.
 */
class SelectionFilter final : public QtWaylandServer::wl_data_device
{
public:
    SelectionFilter();
    ~SelectionFilter() override;

    //! A request to be dispatched next: \a device is to offer \a source.
    void aboutToSetSelection(wl_resource *device, wl_resource *source);

protected:
    //! Reached instead of Qt's, for this one request.
    void data_device_set_selection(Resource *resource, wl_resource *source, uint32_t serial) override;

private:
    wl_data_device *m_qtDevice = nullptr;
    //! What Qt has as the selection: the last source set, while it exists.
    wl_resource *m_source = nullptr;
    QWaylandDestroyListener m_sourceDestroyed;
};

} // namespace bqs
