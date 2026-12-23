#include "compositor/DataDevice.hpp"

#include "compositor/Subsurface.hpp"

#include <QWaylandCompositor>
#include <QWaylandSurface>
#include <QWaylandSurfaceRole>

#include <unistd.h>

namespace bqs {

namespace {

//! Whether \a actions has only bits there are.
bool areActions(uint actions)
{
    return (actions & ~uint(AllActions)) == 0;
}

//! What a Wayland client offers. It lives as long as its wl_data_source.
class ClientSource final : public DragSource, public QtWaylandServer::wl_data_source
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

    // Before version 3 every drag was a copy, and the source was told no more.
    uint actions() const override { return hasActions() ? m_actions : uint(CopyAction); }
    void accepted(const QString &mimeType) override
    {
        wl_data_source_send_target(resource()->handle, mimeType.isEmpty() ? nullptr : mimeType.toUtf8().constData());
    }
    void setAction(uint action) override
    {
        if (hasActions())
            send_action(action);
    }
    void dropPerformed() override
    {
        if (hasActions())
            send_dnd_drop_performed();
    }
    void finish() override
    {
        if (hasActions())
            send_dnd_finished();
    }

protected:
    void data_source_offer(Resource *, const QString &mimeType) override
    {
        if (!m_mimeTypes.contains(mimeType))
            m_mimeTypes.append(mimeType);
    }

    void data_source_set_actions(Resource *resource, uint32_t actions) override
    {
        if (!areActions(actions)) {
            wl_resource_post_error(resource->handle, error_invalid_action_mask, "no such action");
            return;
        }
        m_actions = actions;
        emit actionsChanged();
    }

    void data_source_destroy(Resource *resource) override { wl_resource_destroy(resource->handle); }
    void data_source_destroy_resource(Resource *) override { delete this; }

private:
    bool hasActions() const
    {
        return wl_resource_get_version(resource()->handle) >= WL_DATA_SOURCE_ACTION_SINCE_VERSION;
    }

    QStringList m_mimeTypes;
    uint m_actions = NoAction;
};

//! What one data device of the target answers to a drag.
struct Answer
{
    QString mimeType;
    uint actions = NoAction;
    uint preferredAction = NoAction;
};

//! A source as one data device of one client is told of it.
class Offer : public QtWaylandServer::wl_data_offer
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

    void data_offer_finish(Resource *resource) override
    {
        wl_resource_post_error(resource->handle, error_invalid_finish, "nothing was dropped");
    }
    void data_offer_set_actions(Resource *resource, uint32_t, uint32_t) override
    {
        wl_resource_post_error(resource->handle, error_invalid_offer, "this is no drag");
    }

    void data_offer_destroy(Resource *resource) override { wl_resource_destroy(resource->handle); }
    void data_offer_destroy_resource(Resource *) override { delete this; }

    QPointer<SelectionSource> m_source;
};

} // namespace

/*!
 * A Wayland client with a drag over one of its surfaces.
 *
 * Every data device the client has is told, and may answer; what counts is the
 * answer of one that takes the drag.
 */
class DataDevice::Target final : public DragTarget
{
public:
    Target(DataDevice *device, const Drag *drag, QWaylandSurface *surface, const QPointF &position)
        : m_device(device), m_resources(device->resourceMap().values(surface->waylandClient()))
    {
        device->m_targets.append(this);
        const uint32_t serial = device->m_compositor->nextSerial();
        for (Resource *resource : std::as_const(m_resources)) {
            DragOffer *offer = drag->source() ? new DragOffer(this, drag->source(), device, resource) : nullptr;
            if (offer)
                m_offers.append(offer);
            device->send_enter(resource->handle, serial, surface->resource(), wl_fixed_from_double(position.x()),
                               wl_fixed_from_double(position.y()), offer ? offer->resource()->handle : nullptr);
        }
        // Only a source from X11 has others later on.
        if (DragSource *source = drag->source()) {
            connect(source, &DragSource::actionsChanged, this, [this, source] {
                for (DragOffer *offer : std::as_const(m_offers))
                    offer->setSourceActions(source->actions());
            });
        }
    }

    ~Target() override
    {
        m_device->m_targets.removeOne(this);
        for (DragOffer *offer : std::as_const(m_offers))
            offer->retire();
    }

    void move(const QPointF &position) override
    {
        const uint32_t time = m_device->m_compositor->currentTimeMsecs();
        for (Resource *resource : std::as_const(m_resources)) {
            m_device->send_motion(resource->handle, time, wl_fixed_from_double(position.x()),
                                  wl_fixed_from_double(position.y()));
        }
    }

    void leave() override
    {
        for (Resource *resource : std::as_const(m_resources))
            m_device->send_leave(resource->handle);
        m_resources.clear();
    }

    void drop() override
    {
        m_dropped = true;
        for (Resource *resource : std::as_const(m_resources))
            m_device->send_drop(resource->handle);
        leave();
    }

    void setAction(uint action) override
    {
        for (DragOffer *offer : std::as_const(m_offers))
            offer->setAction(action);
    }

    QString mimeType() const override { return answer().mimeType; }
    uint actions() const override { return answer().actions; }
    uint preferredAction() const override { return answer().preferredAction; }

    void removeDevice(Resource *resource) { m_resources.removeOne(resource); }

private:
    class DragOffer final : public Offer
    {
    public:
        DragOffer(Target *target, DragSource *source, DataDevice *device, DataDevice::Resource *resource)
            : Offer(source, device, resource), m_target(target)
        {
            setSourceActions(source->actions());
        }

        const Answer &answer() const { return m_answer; }
        void setSourceActions(uint actions)
        {
            if (hasActions())
                send_source_actions(actions);
        }
        void setAction(uint action)
        {
            if (hasActions())
                send_action(action);
        }
        //! The drag has moved on, and what it brought is no longer for this client.
        void retire()
        {
            m_target = nullptr;
            m_source = nullptr;
        }

    protected:
        void data_offer_accept(Resource *, uint32_t, const QString &mimeType) override
        {
            if (!m_target)
                return;
            m_answer.mimeType = mimeType;
            // An older client knows no others, and has no way to say so.
            if (!hasActions())
                m_answer.actions = mimeType.isEmpty() ? NoAction : CopyAction;
            emit m_target->answered();
        }

        void data_offer_set_actions(Resource *resource, uint32_t actions, uint32_t preferred) override
        {
            if (!areActions(actions) || !areActions(preferred) || (preferred & (preferred - 1))) {
                wl_resource_post_error(resource->handle,
                                       areActions(actions) ? error_invalid_action : error_invalid_action_mask,
                                       "no such action");
                return;
            }
            if (!m_target)
                return;
            m_answer.actions = actions;
            m_answer.preferredAction = preferred;
            emit m_target->answered();
        }

        void data_offer_finish(Resource *resource) override
        {
            if (!m_target)
                return;
            if (!m_target->m_dropped) {
                Offer::data_offer_finish(resource);
                return;
            }
            m_target->finish(this, true);
        }

        void data_offer_destroy_resource(Resource *) override
        {
            // Older clients have no other way to say that they are done.
            if (m_target)
                m_target->finish(this, !hasActions());
            delete this;
        }

    private:
        bool hasActions() const
        {
            return wl_resource_get_version(resource()->handle) >= WL_DATA_OFFER_ACTION_SINCE_VERSION;
        }

        Target *m_target;
        Answer m_answer;
    };

    //! \a offer needs nothing more.
    void finish(DragOffer *offer, bool taken)
    {
        const bool counts = m_offers.size() == 1 || !offer->answer().mimeType.isEmpty();
        m_offers.removeOne(offer);
        offer->retire();
        if (m_dropped && counts)
            emit finished(taken);
        else if (!m_dropped)
            emit answered();
    }

    Answer answer() const
    {
        for (const DragOffer *offer : m_offers) {
            if (!offer->answer().mimeType.isEmpty() && offer->answer().actions != NoAction)
                return offer->answer();
        }
        return m_offers.isEmpty() ? Answer() : m_offers.constFirst()->answer();
    }

    DataDevice *m_device;
    QList<Resource *> m_resources;
    QList<DragOffer *> m_offers;
    bool m_dropped = false;
};

class DataDevice::Manager final : public QtWaylandServer::wl_data_device_manager
{
public:
    // The one with copying and moving. The next only lets the global be released.
    explicit Manager(DataDevice *device)
        : QtWaylandServer::wl_data_device_manager(device->m_compositor->display(), 3), m_device(device)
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
    : Selection(compositor->defaultSeat()), m_compositor(compositor)
{
    removeQtDataDeviceManager(compositor);
    m_manager = std::make_unique<Manager>(this);
}

DataDevice::~DataDevice()
{
    // Their targets still use this. A drop may be waiting for its data even now.
    qDeleteAll(findChildren<Drag *>(Qt::FindDirectChildrenOnly));
}

void DataDevice::addClientDevice(wl_client *client, uint32_t id, int version)
{
    Resource *resource = add(client, id, version);
    // It missed the focus change that would have told it.
    if (hasKeyboard(client))
        sendSelection(resource);
}

void DataDevice::sendSelection(wl_client *client)
{
    const auto resources = resourceMap().values(client);
    for (Resource *resource : resources)
        sendSelection(resource);
}

void DataDevice::sendSelection(Resource *resource)
{
    // Without a selection too: the client may still have the offer of an old one.
    auto *offer = selection() ? new Offer(selection(), this, resource) : nullptr;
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
    for (Target *target : std::as_const(m_targets))
        target->removeDevice(resource);
}

void DataDevice::data_device_start_drag(Resource *resource, wl_resource *source, wl_resource *origin, wl_resource *icon,
                                        uint32_t)
{
    static QWaylandSurfaceRole iconRole("wl_data_device-icon");
    QWaylandSurface *iconSurface = icon ? QWaylandSurface::fromResource(icon) : nullptr;
    if (iconSurface && !iconSurface->setRole(&iconRole, resource->handle, error_role))
        return;
    emit dragRequested(new Drag(ClientSource::fromResource(source), resource->client(), iconSurface, this),
                       QWaylandSurface::fromResource(origin));
}

DragTarget *DataDevice::enterDrag(const Drag *drag, QWaylandSurface *surface, const QPointF &position)
{
    return new Target(this, drag, surface, position);
}

} // namespace bqs
