#include "compositor/Subsurface.hpp"
#include "compositor/SurfaceView.hpp"

#include <QtWaylandCompositor/private/qwaylandcompositor_p.h>
#include <QtWaylandCompositor/private/qwaylandsurface_p.h>
#include <QtWaylandCompositor/private/qwldatadevicemanager_p.h>
#include <wayland-server-protocol.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace bqs {

class Surface final : public QWaylandSurface
{
public:
    Surface();
    static SurfaceState *state(QWaylandSurface *surface);
};

class SurfaceState final : public QWaylandSurfacePrivate
{
public:
    explicit SurfaceState(Surface *surface) : surface(surface) {}

    struct Layer {
        SurfaceState *child; // nullptr marks the parent in its own stack
        QPoint position;
        bool operator==(const Layer &) const = default;
    };

    Surface *const surface;
    SurfaceState *parent = nullptr;
    wl_resource *subsurfaceResource = nullptr;
    std::unique_ptr<SurfaceView> view;
    QList<Layer> layers;

    void attachTo(SurfaceState *newParent, wl_resource *resource);
    void detach(bool destroyed = false);
    void setPosition(const QPoint &position);
    bool place(SurfaceState *reference, bool above);
    void setSynchronized(bool sync);

protected:
    void surface_commit(Resource *resource) override;
    void surface_frame(Resource *resource, uint32_t callback) override;
    void surface_destroy_resource(Resource *resource) override;

private:
    bool effectivelySynchronized() const;
    void applyLayout(const QList<Layer> &layout);
    bool applyCommit(const QList<Layer> &layout);
    bool applyCachedCommit();
    bool applySynchronizedChildren(bool inheritedSync);
    void flushDesynchronized();
    void scheduleFrame();
    void updateTreeBounds();

    QList<Layer> pendingLayers;
    QList<Layer> cachedLayers;
    std::optional<decltype(pending)> cachedCommit;
    qsizetype uncommittedCallbacks = 0;
    bool synchronized = true;
};

Surface::Surface() : QWaylandSurface(*new SurfaceState(this)) {}

SurfaceState *Surface::state(QWaylandSurface *surface)
{
    if (dynamic_cast<Surface *>(surface))
        return static_cast<SurfaceState *>(QWaylandSurfacePrivate::get(surface));
    return nullptr;
}

void SurfaceState::scheduleFrame()
{
    emit compositor->subsurfaceChanged(surface, parent ? parent->surface : nullptr);
}

void SurfaceState::updateTreeBounds()
{
    auto *root = this;
    while (root->parent)
        root = root->parent;
    if (auto *rootView = qobject_cast<SurfaceView *>(root->surface->primaryView()))
        rootView->updateSubsurfaceBounds();
}

void SurfaceState::attachTo(SurfaceState *newParent, wl_resource *resource)
{
    parent = newParent;
    subsurfaceResource = resource;
    synchronized = true;
    view = std::make_unique<SurfaceView>(surface);
    if (parent->pendingLayers.isEmpty())
        parent->pendingLayers.append(Layer{nullptr, {}});
    parent->pendingLayers.append(Layer{this, {}});
}

void SurfaceState::detach(bool destroyed)
{
    if (!parent)
        return;

    const auto remove = [this](QList<Layer> &stack) {
        stack.removeIf([this](const Layer &layer) { return layer.child == this; });
        if (stack.size() == 1)
            stack.clear();
    };
    auto *oldParent = std::exchange(parent, nullptr);
    remove(oldParent->layers);
    remove(oldParent->pendingLayers);
    remove(oldParent->cachedLayers);
    oldParent->updateTreeBounds();
    view.reset();
    if (!destroyed)
        flushDesynchronized();
    scheduleFrame();
}

void SurfaceState::setPosition(const QPoint &position)
{
    if (!parent)
        return;
    for (Layer &layer : parent->pendingLayers) {
        if (layer.child == this) {
            layer.position = position;
            break;
        }
    }
}

bool SurfaceState::place(SurfaceState *reference, bool above)
{
    if (!parent)
        return true;
    if (!reference || reference == this || (reference != parent && reference->parent != parent))
        return false;

    auto &stack = parent->pendingLayers;
    const auto indexOf = [&stack](SurfaceState *child) {
        return std::find_if(stack.cbegin(), stack.cend(),
                            [child](const Layer &layer) { return layer.child == child; }) - stack.cbegin();
    };
    const Layer layer = stack.takeAt(indexOf(this));
    stack.insert(indexOf(reference == parent ? nullptr : reference) + int(above), layer);
    return true;
}

bool SurfaceState::effectivelySynchronized() const
{
    for (auto *state = this; state->parent; state = state->parent) {
        if (state->synchronized)
            return true;
    }
    return false;
}

void SurfaceState::setSynchronized(bool sync)
{
    synchronized = sync;
    if (parent && !sync && !effectivelySynchronized())
        flushDesynchronized();
}

void SurfaceState::flushDesynchronized()
{
    bool applied = false;
    bool geometryChanged = false;
    QList<SurfaceState *> stack{this};
    while (!stack.isEmpty()) {
        auto *state = stack.takeLast();
        if (state->cachedCommit) {
            applied = true;
            geometryChanged |= state->applyCachedCommit();
            geometryChanged |= state->applySynchronizedChildren(true);
        }
        for (const Layer &layer : std::as_const(state->pendingLayers)) {
            if (layer.child && !layer.child->synchronized)
                stack.append(layer.child);
        }
    }
    if (geometryChanged)
        updateTreeBounds();
    if (applied)
        scheduleFrame();
}

void SurfaceState::surface_frame(Resource *resource, uint32_t callback)
{
    QWaylandSurfacePrivate::surface_frame(resource, callback);
    ++uncommittedCallbacks;
}

void SurfaceState::surface_commit(Resource *)
{
    uncommittedCallbacks = 0;
    if (effectivelySynchronized()) {
        if (cachedCommit) {
            if (!pending.newlyAttached) {
                pending.buffer = cachedCommit->buffer;
                pending.newlyAttached = cachedCommit->newlyAttached;
            }
            pending.surfaceDamage |= cachedCommit->surfaceDamage;
            pending.bufferDamage |= cachedCommit->bufferDamage;
        }
        // A superseded cached buffer still needs a release event.
        if (auto *resource = pending.buffer.wl_buffer()) {
            if (auto *buffer = getBuffer(resource))
                buffer->setCommitted(pending.surfaceDamage);
        }
        cachedCommit = pending;
        cachedLayers = pendingLayers;
        pending.buffer = {};
        pending.newlyAttached = false;
        pending.offset = {};
        pending.surfaceDamage = {};
        pending.bufferDamage = {};
        return;
    }

    const bool hadChildren = !layers.isEmpty();
    bool geometryChanged = applyCommit(pendingLayers);
    if (view || hadChildren || !layers.isEmpty()) {
        geometryChanged |= applySynchronizedChildren(false);
        if (geometryChanged)
            updateTreeBounds();
        scheduleFrame();
    }
}

void SurfaceState::applyLayout(const QList<Layer> &layout)
{
    layers = layout;
    for (const Layer &layer : std::as_const(layers)) {
        if (layer.child)
            layer.child->view->setSubsurfacePosition(surface, layer.position);
    }
}

bool SurfaceState::applyCommit(const QList<Layer> &layout)
{
    const bool layoutChanged = layers != layout;
    const QSize oldSize = destinationSize;
    const bool wasMapped = hasContent;
    if (layoutChanged)
        applyLayout(layout);
    // Qt calls bufferCommitted even for a frame request with no new buffer
    // or damage. Preserve the texture revision for these commits.
    SurfaceView *targetView = view ? view.get() : qobject_cast<SurfaceView *>(surface->primaryView());
    if (targetView)
        targetView->m_subsurfaceBufferUnchanged = !pending.newlyAttached
                && pending.surfaceDamage.isEmpty() && pending.bufferDamage.isEmpty();
    if (targetView)
        targetView->m_requestedDamage = {pending.surfaceDamage, pending.bufferDamage};
    QWaylandSurfacePrivate::surface_commit(resource());
    if (targetView) {
        targetView->m_requestedDamage.reset();
        targetView->m_subsurfaceBufferUnchanged = false;
        if (!surface->hasContent())
            targetView->advance();
    }
    return layoutChanged || oldSize != destinationSize || wasMapped != hasContent;
}

bool SurfaceState::applySynchronizedChildren(bool inheritedSync)
{
    QList<SurfaceState *> stack;
    const auto queueChildren = [&stack](const QList<Layer> &layers, bool inherited) {
        for (auto it = layers.crbegin(); it != layers.crend(); ++it) {
            if (it->child && (inherited || it->child->synchronized))
                stack.append(it->child);
        }
    };

    // The entire synchronized branch applies together, even through surfaces
    // that did not cache a commit. Keep depth off the C++ call stack.
    bool geometryChanged = false;
    queueChildren(layers, inheritedSync);
    while (!stack.isEmpty()) {
        auto *child = stack.takeLast();
        if (child->cachedCommit)
            geometryChanged |= child->applyCachedCommit();
        queueChildren(child->layers, true);
    }
    return geometryChanged;
}

bool SurfaceState::applyCachedCommit()
{
    // Qt owns the callback resources. Leave requests made after the cached
    // commit pending while Qt applies that commit's buffer and regions.
    QList<QtWayland::FrameCallback *> laterCallbacks;
    if (uncommittedCallbacks) {
        const qsizetype first = qMax<qsizetype>(0, pendingFrameCallbacks.size() - uncommittedCallbacks);
        laterCallbacks = pendingFrameCallbacks.sliced(first);
        pendingFrameCallbacks.resize(first);
    }
    const auto next = std::exchange(pending, *cachedCommit);
    cachedCommit.reset();
    const bool changed = applyCommit(std::exchange(cachedLayers, {}));
    pending = next;
    pendingFrameCallbacks = std::move(laterCallbacks);
    return changed;
}

void SurfaceState::surface_destroy_resource(Resource *resource)
{
    if (subsurfaceResource)
        wl_resource_set_user_data(subsurfaceResource, nullptr);
    detach(true);
    const auto children = pendingLayers;
    for (const Layer &layer : children) {
        if (layer.child)
            layer.child->detach();
    }
    QWaylandSurfacePrivate::surface_destroy_resource(resource);
}

namespace {

SurfaceState *resourceState(wl_resource *resource)
{
    return static_cast<SurfaceState *>(wl_resource_get_user_data(resource));
}

const struct wl_subsurface_interface subsurfaceImplementation = {
    .destroy = [](wl_client *, wl_resource *resource) { wl_resource_destroy(resource); },
    .set_position = [](wl_client *, wl_resource *resource, int32_t x, int32_t y) {
        if (auto *state = resourceState(resource))
            state->setPosition({x, y});
    },
    .place_above = [](wl_client *, wl_resource *resource, wl_resource *reference) {
        if (auto *state = resourceState(resource);
            state && !state->place(Surface::state(QWaylandSurface::fromResource(reference)), true))
            wl_resource_post_error(resource, WL_SUBSURFACE_ERROR_BAD_SURFACE, "reference is neither parent nor sibling");
    },
    .place_below = [](wl_client *, wl_resource *resource, wl_resource *reference) {
        if (auto *state = resourceState(resource);
            state && !state->place(Surface::state(QWaylandSurface::fromResource(reference)), false))
            wl_resource_post_error(resource, WL_SUBSURFACE_ERROR_BAD_SURFACE, "reference is neither parent nor sibling");
    },
    .set_sync = [](wl_client *, wl_resource *resource) {
        if (auto *state = resourceState(resource))
            state->setSynchronized(true);
    },
    .set_desync = [](wl_client *, wl_resource *resource) {
        if (auto *state = resourceState(resource))
            state->setSynchronized(false);
    },
};

// Keep Qt's compositor and wl_surface implementation while providing the
// wl_subsurface requests and commit semantics it leaves to the compositor.
class SubsurfaceCompositorPrivate final : public QWaylandCompositorPrivate
{
public:
    using QWaylandCompositorPrivate::QWaylandCompositorPrivate;

    void removeDataDeviceManager() { delete std::exchange(data_device_manager, nullptr); }

protected:
    QWaylandSurface *createDefaultSurface() override { return new Surface; }

    void subcompositor_get_subsurface(QtWaylandServer::wl_subcompositor::Resource *request,
                                     uint32_t id, wl_resource *childResource,
                                     wl_resource *parentResource) override
    {
        auto *child = Surface::state(QWaylandSurface::fromResource(childResource));
        auto *parent = Surface::state(QWaylandSurface::fromResource(parentResource));
        if (!parent) {
            wl_resource_post_error(request->handle, WL_SUBCOMPOSITOR_ERROR_BAD_PARENT, "invalid parent surface");
            return;
        }
        for (auto *ancestor = parent; ancestor; ancestor = ancestor->parent) {
            if (ancestor == child) {
                wl_resource_post_error(request->handle, WL_SUBCOMPOSITOR_ERROR_BAD_PARENT, "cyclic subsurface tree");
                return;
            }
        }

        static QWaylandSurfaceRole role("wl_subsurface");
        if (!child || child->subsurfaceResource) {
            wl_resource_post_error(request->handle, WL_SUBCOMPOSITOR_ERROR_BAD_SURFACE, "invalid subsurface");
            return;
        }
        if (!child->surface->setRole(&role, request->handle, WL_SUBCOMPOSITOR_ERROR_BAD_SURFACE))
            return;

        wl_resource *resource = wl_resource_create(request->client(), &wl_subsurface_interface, 1, id);
        if (!resource) {
            wl_client_post_no_memory(request->client());
            return;
        }
        child->attachTo(parent, resource);
        wl_resource_set_implementation(resource, &subsurfaceImplementation, child, [](wl_resource *resource) {
            if (auto *state = resourceState(resource)) {
                state->subsurfaceResource = nullptr;
                state->detach();
            }
        });
    }
};

} // namespace

QWaylandCompositorPrivate &createSubsurfaceCompositorPrivate(QWaylandCompositor *compositor)
{
    return *new SubsurfaceCompositorPrivate(compositor);
}

void removeQtDataDeviceManager(QWaylandCompositor *compositor)
{
    static_cast<SubsurfaceCompositorPrivate *>(QWaylandCompositorPrivate::get(compositor))->removeDataDeviceManager();
}

SurfaceState *SurfaceView::subsurfaceStateFor(QWaylandSurface *surface)
{
    return Surface::state(surface);
}

bool SurfaceView::declaredOpaque() const
{
    QWaylandSurface *s = surface();
    // QWaylandSurface::isOpaque() only looks at the bounding rectangle of the
    // region, which also holds for a region that leaves out rounded corners.
    if (!s || !s->isOpaque())
        return false;
    const auto *priv = QWaylandSurfacePrivate::get(s);
    return (QRegion(QRect(QPoint(0, 0), s->destinationSize())) - priv->opaqueRegion).isEmpty();
}

QRegion SurfaceView::declaredOpaqueRegion() const
{
    QWaylandSurface *s = surface();
    if (!s || !s->hasContent())
        return {};
    const QRect bounds(QPoint(0, 0), s->destinationSize());
    if (bounds.isEmpty())
        return {};
    auto *priv = QWaylandSurfacePrivate::get(s);
    if (!priv || priv->opaqueRegion.isEmpty())
        return {};
    return priv->opaqueRegion & QRegion(bounds);
}

QList<SurfaceView *> SurfaceView::subsurfaceTree()
{
    auto *root = m_subsurfaceState;
    if (!root || !surface() || root->layers.isEmpty() || !hasContent())
        return {};

    struct Entry {
        SurfaceView *view;
        const QList<SurfaceState::Layer> *layers;
        qsizetype next;
    };
    QList<SurfaceView *> result;
    QList<Entry> stack{{this, &root->layers, 0}};
    while (!stack.isEmpty()) {
        Entry &entry = stack.last();
        if (entry.next == entry.layers->size()) {
            stack.removeLast();
            continue;
        }
        const auto &layer = entry.layers->at(entry.next++);
        if (!layer.child) {
            result.append(entry.view);
        } else if (auto *childView = layer.child->view.get(); childView->hasContent()) {
            if (layer.child->layers.isEmpty())
                result.append(childView);
            else
                stack.append({childView, &layer.child->layers, 0});
        }
    }
    return result;
}

} // namespace bqs
