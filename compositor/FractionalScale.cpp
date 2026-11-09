#include "compositor/FractionalScale.hpp"
#include "qwayland-server-fractional-scale-v1.h"

#include <QHash>
#include <QPointer>
#include <QWaylandCompositor>
#include <QWaylandSurface>
#include <wayland-server-core.h>

namespace bqs {

class FractionalScaleManager::Impl final : public QtWaylandServer::wp_fractional_scale_manager_v1
{
public:
    class Scale final : public QObject, public QtWaylandServer::wp_fractional_scale_v1
    {
    public:
        Impl *manager;
        QPointer<QWaylandSurface> surface;
        uint32_t lastScale = 0;
        Scale(Impl *manager, QWaylandSurface *surface, wl_client *client, uint32_t id)
            : QtWaylandServer::wp_fractional_scale_v1(client, id, 1), manager(manager), surface(surface)
        {
            connect(surface, &QWaylandSurface::surfaceDestroyed, this, [this, surface] {
                this->manager->surfaces.remove(surface);
                this->surface = nullptr;
            });
        }
        void update()
        {
            if (!surface)
                return;
            const uint32_t scale = uint32_t(qMax(120, qRound(manager->scaleForSurface(surface) * 120)));
            if (lastScale != scale) {
                lastScale = scale;
                send_preferred_scale(scale);
            }
        }
    protected:
        void wp_fractional_scale_v1_destroy(Resource *resource) override { wl_resource_destroy(resource->handle); }
        void wp_fractional_scale_v1_destroy_resource(Resource *) override
        {
            manager->objects.removeOne(this);
            if (surface)
                manager->surfaces.remove(surface);
            delete this;
        }
    };

    ScaleForSurface scaleForSurface;
    QHash<QWaylandSurface *, Scale *> surfaces;
    QList<Scale *> objects;
    Impl(QWaylandCompositor *compositor, ScaleForSurface callback)
        : QtWaylandServer::wp_fractional_scale_manager_v1(compositor->display(), 1), scaleForSurface(std::move(callback)) { }
    ~Impl() override
    {
        while (!objects.isEmpty())
            wl_resource_destroy(objects.last()->resource()->handle);
    }
protected:
    void wp_fractional_scale_manager_v1_destroy(Resource *resource) override { wl_resource_destroy(resource->handle); }
    void wp_fractional_scale_manager_v1_get_fractional_scale(Resource *resource, uint32_t id, wl_resource *surfaceResource) override
    {
        QWaylandSurface *surface = QWaylandSurface::fromResource(surfaceResource);
        if (!surface)
            return;
        if (surfaces.contains(surface)) {
            wl_resource_post_error(resource->handle, error_fractional_scale_exists, "surface already has a fractional scale object");
            return;
        }
        auto *scale = new Scale(this, surface, resource->client(), id);
        surfaces.insert(surface, scale);
        objects.append(scale);
        scale->update();
    }
};

FractionalScaleManager::FractionalScaleManager(QWaylandCompositor *compositor, ScaleForSurface callback)
    : m_impl(std::make_unique<Impl>(compositor, std::move(callback))) { }

FractionalScaleManager::~FractionalScaleManager() = default;

void FractionalScaleManager::update()
{
    for (auto *scale : std::as_const(m_impl->objects))
        scale->update();
}

} // namespace bqs
