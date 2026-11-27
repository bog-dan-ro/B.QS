#include "compositor/PointerConstraints.hpp"

#include "qwayland-server-pointer-constraints-unstable-v1.h"
#include "qwayland-server-relative-pointer-unstable-v1.h"

#include <QPointer>
#include <QWaylandCompositor>
#include <QWaylandSeat>
#include <QWaylandSurface>
#include <QWaylandView>

#include <wayland-server-core.h>
#include <wayland-server-protocol.h>

namespace bqs {
namespace {

class PointerProtocolManager;

class RelativePointer final : public QtWaylandServer::zwp_relative_pointer_v1
{
public:
    RelativePointer(PointerProtocolManager *manager, struct ::wl_client *client, uint32_t id,
                    struct ::wl_resource *pointer);

    struct ::wl_client *client() const { return m_client; }
    void motion(quint64 timeUsec, const QPointF &delta, const QPointF &unaccelerated);

protected:
    void zwp_relative_pointer_v1_destroy_resource(Resource *) override;
    void zwp_relative_pointer_v1_destroy(Resource *resource) override;

private:
    PointerProtocolManager *m_manager;
    struct ::wl_client *m_client;
    struct ::wl_resource *m_pointer;
};

class LockedPointer final : public QtWaylandServer::zwp_locked_pointer_v1
{
public:
    LockedPointer(PointerProtocolManager *manager, struct ::wl_client *client, uint32_t id,
                  QWaylandSurface *surface, struct ::wl_resource *pointer, uint32_t lifetime);

    QWaylandSurface *surface() const { return m_surface; }
    struct ::wl_resource *pointer() const { return m_pointer; }
    bool active() const { return m_active; }
    bool defunct() const { return m_defunct; }
    void activate();
    void deactivate();

protected:
    void zwp_locked_pointer_v1_destroy_resource(Resource *) override;
    void zwp_locked_pointer_v1_destroy(Resource *resource) override;
    void zwp_locked_pointer_v1_set_cursor_position_hint(Resource *, wl_fixed_t, wl_fixed_t) override;
    void zwp_locked_pointer_v1_set_region(Resource *, struct ::wl_resource *) override;

private:
    PointerProtocolManager *m_manager;
    QPointer<QWaylandSurface> m_surface;
    struct ::wl_resource *m_pointer;
    uint32_t m_lifetime;
    bool m_active = false;
    bool m_defunct = false;
};

class ConfinedPointer final : public QtWaylandServer::zwp_confined_pointer_v1
{
public:
    ConfinedPointer(PointerProtocolManager *manager, struct ::wl_client *client, uint32_t id,
                    QWaylandSurface *surface, struct ::wl_resource *pointer, uint32_t lifetime);

    QWaylandSurface *surface() const { return m_surface; }
    struct ::wl_resource *pointer() const { return m_pointer; }
    void update(QWaylandSurface *focus);

protected:
    void zwp_confined_pointer_v1_destroy_resource(Resource *) override;
    void zwp_confined_pointer_v1_destroy(Resource *resource) override;
    void zwp_confined_pointer_v1_set_region(Resource *, struct ::wl_resource *) override;

private:
    PointerProtocolManager *m_manager;
    QPointer<QWaylandSurface> m_surface;
    struct ::wl_resource *m_pointer;
    uint32_t m_lifetime;
    bool m_active = false;
    bool m_defunct = false;
};

class PointerProtocolManager : public QtWaylandServer::zwp_relative_pointer_manager_v1,
                               public QtWaylandServer::zwp_pointer_constraints_v1
{
public:
    explicit PointerProtocolManager(QWaylandCompositor *compositor)
        : QtWaylandServer::zwp_relative_pointer_manager_v1(compositor->display(), 1),
          QtWaylandServer::zwp_pointer_constraints_v1(compositor->display(), 1),
          m_compositor(compositor)
    {
    }

    bool sendRelativeMotion(QWaylandSurface *focus, const QPointF &delta,
                            const QPointF &unaccelerated, quint64 timeUsec)
    {
        updateConstraints(focus);
        for (RelativePointer *pointer : std::as_const(m_relativePointers)) {
            if (pointer->client() == focus->waylandClient())
                pointer->motion(timeUsec, delta, unaccelerated);
        }
        for (LockedPointer *lock : std::as_const(m_locks)) {
            if (lock->active() && lock->surface() == focus)
                return true;
        }
        return false;
    }

    bool isLocked(const QWaylandSurface *surface) const
    {
        for (const LockedPointer *lock : m_locks) {
            if (lock->active() && lock->surface() == surface)
                return true;
        }
        return false;
    }

    void remove(RelativePointer *pointer) { m_relativePointers.removeOne(pointer); }
    void remove(LockedPointer *pointer) { m_locks.removeOne(pointer); }
    void remove(ConfinedPointer *pointer) { m_confines.removeOne(pointer); }

protected:
    void zwp_relative_pointer_manager_v1_destroy(
            QtWaylandServer::zwp_relative_pointer_manager_v1::Resource *resource) override
    {
        wl_resource_destroy(resource->handle);
    }

    void zwp_relative_pointer_manager_v1_get_relative_pointer(
            QtWaylandServer::zwp_relative_pointer_manager_v1::Resource *resource, uint32_t id,
            struct ::wl_resource *pointer) override
    {
        m_relativePointers.append(new RelativePointer(this, resource->client(), id, pointer));
    }

    void zwp_pointer_constraints_v1_destroy(
            QtWaylandServer::zwp_pointer_constraints_v1::Resource *resource) override
    {
        wl_resource_destroy(resource->handle);
    }

    void zwp_pointer_constraints_v1_lock_pointer(
            QtWaylandServer::zwp_pointer_constraints_v1::Resource *resource, uint32_t id,
            struct ::wl_resource *surfaceResource, struct ::wl_resource *pointer,
            struct ::wl_resource *, uint32_t lifetime) override
    {
        QWaylandSurface *surface = QWaylandSurface::fromResource(surfaceResource);
        if (!surface)
            return;
        if (hasConstraint(surface)) {
            wl_resource_post_error(resource->handle, error_already_constrained,
                                   "surface already has a pointer constraint");
            return;
        }
        auto *lock = new LockedPointer(this, resource->client(), id, surface, pointer, lifetime);
        m_locks.append(lock);
        updateConstraints(pointerFocus());
    }

    void zwp_pointer_constraints_v1_confine_pointer(
            QtWaylandServer::zwp_pointer_constraints_v1::Resource *resource, uint32_t id,
            struct ::wl_resource *surfaceResource, struct ::wl_resource *pointer,
            struct ::wl_resource *, uint32_t lifetime) override
    {
        QWaylandSurface *surface = QWaylandSurface::fromResource(surfaceResource);
        if (!surface)
            return;
        if (hasConstraint(surface)) {
            wl_resource_post_error(resource->handle, error_already_constrained,
                                   "surface already has a pointer constraint");
            return;
        }
        auto *confine =
                new ConfinedPointer(this, resource->client(), id, surface, pointer, lifetime);
        m_confines.append(confine);
        updateConstraints(pointerFocus());
    }

private:
    bool hasConstraint(QWaylandSurface *surface) const
    {
        for (const LockedPointer *lock : m_locks) {
            if (lock->surface() == surface)
                return true;
        }
        for (const ConfinedPointer *confine : m_confines) {
            if (confine->surface() == surface)
                return true;
        }
        return false;
    }

    QWaylandSurface *pointerFocus() const
    {
        QWaylandSeat *seat = m_compositor->defaultSeat();
        QWaylandView *view = seat ? seat->mouseFocus() : nullptr;
        return view ? view->surface() : nullptr;
    }

    void updateConstraints(QWaylandSurface *focus)
    {
        for (LockedPointer *lock : std::as_const(m_locks)) {
            if (!lock->defunct() && lock->surface() == focus)
                lock->activate();
            else
                lock->deactivate();
        }
        for (ConfinedPointer *confine : std::as_const(m_confines))
            confine->update(focus);
    }

    QWaylandCompositor *m_compositor;
    QList<RelativePointer *> m_relativePointers;
    QList<LockedPointer *> m_locks;
    QList<ConfinedPointer *> m_confines;
};

RelativePointer::RelativePointer(PointerProtocolManager *manager, struct ::wl_client *client,
                                 uint32_t id, struct ::wl_resource *pointer)
    : QtWaylandServer::zwp_relative_pointer_v1(client, id, 1), m_manager(manager),
      m_client(client), m_pointer(pointer)
{
}

void RelativePointer::motion(quint64 timeUsec, const QPointF &delta,
                             const QPointF &unaccelerated)
{
    Q_UNUSED(m_pointer);
    send_relative_motion(uint32_t(timeUsec >> 32), uint32_t(timeUsec),
                         wl_fixed_from_double(delta.x()), wl_fixed_from_double(delta.y()),
                         wl_fixed_from_double(unaccelerated.x()),
                         wl_fixed_from_double(unaccelerated.y()));
}

void RelativePointer::zwp_relative_pointer_v1_destroy_resource(Resource *)
{
    m_manager->remove(this);
    delete this;
}

void RelativePointer::zwp_relative_pointer_v1_destroy(Resource *resource)
{
    wl_resource_destroy(resource->handle);
}

LockedPointer::LockedPointer(PointerProtocolManager *manager, struct ::wl_client *client,
                             uint32_t id, QWaylandSurface *surface,
                             struct ::wl_resource *pointer, uint32_t lifetime)
    : QtWaylandServer::zwp_locked_pointer_v1(client, id, 1), m_manager(manager),
      m_surface(surface), m_pointer(pointer), m_lifetime(lifetime)
{
}

void LockedPointer::activate()
{
    if (m_active || m_defunct || !m_surface)
        return;
    m_active = true;
    send_locked();
}

void LockedPointer::deactivate()
{
    if (!m_active)
        return;
    m_active = false;
    send_unlocked();
    if (m_lifetime == QtWaylandServer::zwp_pointer_constraints_v1::lifetime_oneshot)
        m_defunct = true;
}

void LockedPointer::zwp_locked_pointer_v1_destroy_resource(Resource *)
{
    m_manager->remove(this);
    delete this;
}

void LockedPointer::zwp_locked_pointer_v1_destroy(Resource *resource)
{
    wl_resource_destroy(resource->handle);
}

void LockedPointer::zwp_locked_pointer_v1_set_cursor_position_hint(Resource *, wl_fixed_t,
                                                                    wl_fixed_t)
{
}

void LockedPointer::zwp_locked_pointer_v1_set_region(Resource *, struct ::wl_resource *)
{
}

ConfinedPointer::ConfinedPointer(PointerProtocolManager *manager, struct ::wl_client *client,
                                 uint32_t id, QWaylandSurface *surface,
                                 struct ::wl_resource *pointer, uint32_t lifetime)
    : QtWaylandServer::zwp_confined_pointer_v1(client, id, 1), m_manager(manager),
      m_surface(surface), m_pointer(pointer), m_lifetime(lifetime)
{
}

void ConfinedPointer::update(QWaylandSurface *focus)
{
    Q_UNUSED(m_pointer);
    const bool wanted = !m_defunct && m_surface && m_surface == focus;
    if (wanted == m_active)
        return;
    m_active = wanted;
    if (m_active) {
        send_confined();
    } else {
        send_unconfined();
        if (m_lifetime == QtWaylandServer::zwp_pointer_constraints_v1::lifetime_oneshot)
            m_defunct = true;
    }
}

void ConfinedPointer::zwp_confined_pointer_v1_destroy_resource(Resource *)
{
    m_manager->remove(this);
    delete this;
}

void ConfinedPointer::zwp_confined_pointer_v1_destroy(Resource *resource)
{
    wl_resource_destroy(resource->handle);
}

void ConfinedPointer::zwp_confined_pointer_v1_set_region(Resource *, struct ::wl_resource *)
{
}

} // namespace

class PointerConstraints::Impl final : public PointerProtocolManager
{
public:
    using PointerProtocolManager::PointerProtocolManager;
};

PointerConstraints::PointerConstraints(QWaylandCompositor *compositor)
    : m_impl(std::make_unique<Impl>(compositor))
{
}

PointerConstraints::~PointerConstraints() = default;

bool PointerConstraints::sendRelativeMotion(QWaylandSurface *focus, const QPointF &delta,
                                            const QPointF &unaccelerated, quint64 timeUsec)
{
    return m_impl->sendRelativeMotion(focus, delta, unaccelerated, timeUsec);
}

bool PointerConstraints::isLocked(const QWaylandSurface *surface) const
{
    return m_impl->isLocked(surface);
}

} // namespace bqs
