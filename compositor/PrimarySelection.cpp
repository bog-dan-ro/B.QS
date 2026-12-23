#include "compositor/PrimarySelection.hpp"

#include <QPointer>
#include <QWaylandCompositor>

#include <unistd.h>

namespace bqs {

namespace {

using DeviceProtocol = QtWaylandServer::zwp_primary_selection_device_v1;

//! The text a Wayland client has marked. It lives as long as the client's source.
class ClientSource final : public SelectionSource, public QtWaylandServer::zwp_primary_selection_source_v1
{
public:
    ClientSource(wl_client *client, uint32_t id, int version)
        : QtWaylandServer::zwp_primary_selection_source_v1(client, id, version)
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
    void zwp_primary_selection_source_v1_offer(Resource *, const QString &mimeType) override
    {
        if (!m_mimeTypes.contains(mimeType))
            m_mimeTypes.append(mimeType);
    }
    void zwp_primary_selection_source_v1_destroy(Resource *resource) override { wl_resource_destroy(resource->handle); }
    void zwp_primary_selection_source_v1_destroy_resource(Resource *) override { delete this; }

private:
    QStringList m_mimeTypes;
};

class Offer final : public QtWaylandServer::zwp_primary_selection_offer_v1
{
public:
    Offer(SelectionSource *source, DeviceProtocol *device, DeviceProtocol::Resource *target)
        : QtWaylandServer::zwp_primary_selection_offer_v1(target->client(), 0, target->version()), m_source(source)
    {
        device->send_data_offer(target->handle, resource()->handle);
        const QStringList mimeTypes = source->mimeTypes();
        for (const QString &mimeType : mimeTypes)
            send_offer(mimeType);
    }

protected:
    void zwp_primary_selection_offer_v1_receive(Resource *, const QString &mimeType, int32_t fd) override
    {
        if (m_source)
            m_source->send(mimeType, fd);
        else
            ::close(fd);
    }
    void zwp_primary_selection_offer_v1_destroy(Resource *resource) override { wl_resource_destroy(resource->handle); }
    void zwp_primary_selection_offer_v1_destroy_resource(Resource *) override { delete this; }

private:
    QPointer<SelectionSource> m_source;
};

} // namespace

class PrimarySelection::Manager final : public QtWaylandServer::zwp_primary_selection_device_manager_v1
{
public:
    Manager(QWaylandCompositor *compositor, PrimarySelection *selection)
        : QtWaylandServer::zwp_primary_selection_device_manager_v1(compositor->display(), 1), m_selection(selection)
    {
    }

protected:
    void zwp_primary_selection_device_manager_v1_create_source(Resource *resource, uint32_t id) override
    {
        new ClientSource(resource->client(), id, resource->version());
    }
    void zwp_primary_selection_device_manager_v1_get_device(Resource *resource, uint32_t id, wl_resource *) override
    {
        auto *device = m_selection->add(resource->client(), id, resource->version());
        // It missed the focus change that would have told it.
        if (m_selection->hasKeyboard(resource->client()))
            m_selection->sendSelection(device);
    }
    void zwp_primary_selection_device_manager_v1_destroy(Resource *resource) override
    {
        wl_resource_destroy(resource->handle);
    }

private:
    PrimarySelection *m_selection;
};

PrimarySelection::PrimarySelection(QWaylandCompositor *compositor)
    : Selection(compositor->defaultSeat()), m_manager(std::make_unique<Manager>(compositor, this))
{
}

PrimarySelection::~PrimarySelection() = default;

void PrimarySelection::sendSelection(wl_client *client)
{
    const auto resources = resourceMap().values(client);
    for (Resource *resource : resources)
        sendSelection(resource);
}

void PrimarySelection::sendSelection(Resource *resource)
{
    // Without a selection too: the client may still have the offer of an old one.
    auto *offer = selection() ? new Offer(selection(), this, resource) : nullptr;
    send_selection(resource->handle, offer ? offer->resource()->handle : nullptr);
}

void PrimarySelection::zwp_primary_selection_device_v1_set_selection(Resource *, wl_resource *source, uint32_t)
{
    setSelection(ClientSource::fromResource(source));
}

void PrimarySelection::zwp_primary_selection_device_v1_destroy(Resource *resource)
{
    wl_resource_destroy(resource->handle);
}

} // namespace bqs
