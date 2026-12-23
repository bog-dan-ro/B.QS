#include "compositor/DataDevice.hpp"

#include "compositor/Subsurface.hpp"

#include <QWaylandCompositor>
#include <QWaylandSeat>
#include <QWaylandSurface>

#include <unistd.h>

namespace bqs {

namespace {

//! What a Wayland client offers. It lives as long as its wl_data_source.
class ClientSource final : public SelectionSource, public QtWaylandServer::wl_data_source
{
public:
    ClientSource(wl_client *client, uint32_t id, int version)
        : QtWaylandServer::wl_data_source(client, id, version)
    {
    }

    static ClientSource *fromResource(wl_resource *resource)
    {
        return resource ? static_cast<ClientSource *>(Resource::fromResource(resource)->object()) : nullptr;
    }

    QStringList mimeTypes() const override { return m_mimeTypes; }

    void send(const QString &mimeType, int fd) override
    {
        send_send(mimeType, fd);
        ::close(fd);
    }

    void cancel() override { send_cancelled(); }

protected:
    void data_source_offer(Resource *, const QString &mimeType) override
    {
        if (!m_mimeTypes.contains(mimeType))
            m_mimeTypes.append(mimeType);
    }

    void data_source_destroy(Resource *resource) override { wl_resource_destroy(resource->handle); }
    void data_source_destroy_resource(Resource *) override { delete this; }

private:
    QStringList m_mimeTypes;
};

//! A source as one data device of one client is told of it.
class Offer final : public QtWaylandServer::wl_data_offer
{
public:
    Offer(SelectionSource *source, QtWaylandServer::wl_data_device *device,
          QtWaylandServer::wl_data_device::Resource *target)
        : QtWaylandServer::wl_data_offer(target->client(), 0, target->version()), m_source(source)
    {
        device->send_data_offer(target->handle, resource()->handle);
        const QStringList mimeTypes = source->mimeTypes();
        for (const QString &mimeType : mimeTypes)
            send_offer(mimeType);
    }

protected:
    void data_offer_receive(Resource *, const QString &mimeType, int32_t fd) override
    {
        // The source of an offer the client still holds may be long gone.
        if (m_source)
            m_source->send(mimeType, fd);
        else
            ::close(fd);
    }

    void data_offer_accept(Resource *, uint32_t, const QString &mimeType) override
    {
        if (auto *source = dynamic_cast<ClientSource *>(m_source.data()))
            source->send_target(mimeType);
    }

    void data_offer_destroy(Resource *resource) override { wl_resource_destroy(resource->handle); }
    void data_offer_destroy_resource(Resource *) override { delete this; }

private:
    QPointer<SelectionSource> m_source;
};

} // namespace

class DataDevice::Manager final : public QtWaylandServer::wl_data_device_manager
{
public:
    // Version 1, as Qt's: nothing here negotiates the actions of version 3.
    explicit Manager(DataDevice *device)
        : QtWaylandServer::wl_data_device_manager(device->m_compositor->display(), 1), m_device(device)
    {
    }

protected:
    void data_device_manager_create_data_source(Resource *resource, uint32_t id) override
    {
        new ClientSource(resource->client(), id, resource->version());
    }

    void data_device_manager_get_data_device(Resource *resource, uint32_t id, wl_resource *) override
    {
        m_device->addClientDevice(resource->client(), id, resource->version());
    }

private:
    DataDevice *m_device;
};

DataDevice::DataDevice(QWaylandCompositor *compositor)
    : m_compositor(compositor), m_seat(compositor->defaultSeat())
{
    removeQtDataDeviceManager(compositor);
    m_manager = std::make_unique<Manager>(this);
    connect(m_seat, &QWaylandSeat::keyboardFocusChanged, this, &DataDevice::publishSelection);
}

DataDevice::~DataDevice()
{
    if (m_selection)
        disconnect(m_selection, nullptr, this, nullptr);
}

void DataDevice::addClientDevice(wl_client *client, uint32_t id, int version)
{
    Resource *resource = add(client, id, version);
    // It missed the focus change that would have told it.
    if (m_seat->keyboardFocus() && m_seat->keyboardFocus()->waylandClient() == client)
        sendSelection(resource);
}

SelectionSource *DataDevice::selection() const
{
    return m_selection;
}

/*!
 * Put \a source on the clipboard, or nothing.
 *
 * For one copy GTK 3 sets the selection twice, with the same source. That is no
 * change: cancelling the source it replaces, as QtWayland does, would cancel
 * this very one, GTK would destroy it, and the copy would be lost.
 */
void DataDevice::setSelection(SelectionSource *source)
{
    if (source == m_selection)
        return;

    if (SelectionSource *previous = std::exchange(m_selection, source)) {
        disconnect(previous, nullptr, this, nullptr);
        previous->cancel();
    }
    if (source) {
        connect(source, &QObject::destroyed, this, [this] {
            m_selection = nullptr;
            publishSelection();
            emit selectionChanged();
        });
    }
    publishSelection();
    emit selectionChanged();
}

//! The client with the keyboard is the only one that gets to see the clipboard.
void DataDevice::publishSelection()
{
    const QWaylandSurface *focus = m_seat->keyboardFocus();
    if (!focus)
        return;
    const auto resources = resourceMap().values(focus->waylandClient());
    for (Resource *resource : resources)
        sendSelection(resource);
}

void DataDevice::sendSelection(Resource *resource)
{
    // Without a selection too: the client may still have the offer of an old one.
    auto *offer = m_selection ? new Offer(m_selection, this, resource) : nullptr;
    send_selection(resource->handle, offer ? offer->resource()->handle : nullptr);
}

void DataDevice::data_device_set_selection(Resource *, wl_resource *source, uint32_t)
{
    setSelection(ClientSource::fromResource(source));
}

void DataDevice::data_device_release(Resource *resource)
{
    wl_resource_destroy(resource->handle);
}

void DataDevice::data_device_destroy_resource(Resource *resource)
{
    m_dragTargets.removeOne(resource);
}

void DataDevice::data_device_start_drag(Resource *resource, wl_resource *source, wl_resource *, wl_resource *, uint32_t)
{
    m_dragClient = resource->client();
    m_dragSource = ClientSource::fromResource(source);
}

void DataDevice::setDragFocus(QWaylandSurface *surface, const QPointF &position)
{
    for (Resource *resource : std::as_const(m_dragTargets))
        send_leave(resource->handle);
    m_dragTargets.clear();
    m_dragFocus = nullptr;

    // A drag without a source is its client's own business.
    if (!surface || (!m_dragSource && surface->waylandClient() != m_dragClient))
        return;

    const uint32_t serial = m_compositor->nextSerial();
    m_dragFocus = surface;
    m_dragTargets = resourceMap().values(surface->waylandClient());
    for (Resource *resource : std::as_const(m_dragTargets)) {
        auto *offer = m_dragSource ? new Offer(m_dragSource, this, resource) : nullptr;
        send_enter(resource->handle, serial, surface->resource(), wl_fixed_from_double(position.x()),
                   wl_fixed_from_double(position.y()), offer ? offer->resource()->handle : nullptr);
    }
}

void DataDevice::dragMove(QWaylandSurface *target, const QPointF &position)
{
    if (target != m_dragFocus)
        setDragFocus(target, position);
    if (!target)
        return;
    const uint32_t time = m_compositor->currentTimeMsecs();
    for (Resource *resource : std::as_const(m_dragTargets))
        send_motion(resource->handle, time, wl_fixed_from_double(position.x()), wl_fixed_from_double(position.y()));
}

void DataDevice::drop()
{
    if (!m_dragTargets.isEmpty()) {
        for (Resource *resource : std::as_const(m_dragTargets))
            send_drop(resource->handle);
        setDragFocus(nullptr, {});
    } else if (m_dragSource) {
        m_dragSource->cancel();
    }
    m_dragSource = nullptr;
    m_dragClient = nullptr;
}

void DataDevice::cancelDrag()
{
    setDragFocus(nullptr, {});
}

} // namespace bqs
