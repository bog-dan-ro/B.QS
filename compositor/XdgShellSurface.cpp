#include "compositor/XdgShellSurface.hpp"
#include "compositor/SurfaceView.hpp"

#include <QWaylandClient>
#include <QWaylandSurface>
#include <QWaylandOutput>

namespace bqs {

XdgShellSurface::XdgShellSurface(QWaylandXdgToplevel *toplevel, QObject *parent)
    : wm::ShellSurface(parent), m_toplevel(toplevel)
{
    connect(m_toplevel, &QObject::destroyed, this, &ShellSurface::closed);
    connect(m_toplevel, &QWaylandXdgToplevel::titleChanged, this, &ShellSurface::titleChanged);
    connect(m_toplevel, &QWaylandXdgToplevel::appIdChanged, this, &ShellSurface::applicationIdChanged);
    connect(m_toplevel->xdgSurface(), &QWaylandXdgSurface::windowGeometryChanged, this,
            &ShellSurface::windowGeometryChanged);
    connect(m_toplevel, &QWaylandXdgToplevel::startMove, this, [this] { emit moveRequested(); });
    connect(m_toplevel, &QWaylandXdgToplevel::startResize, this,
            [this](QWaylandSeat *, Qt::Edges edges) { emit resizeRequested(edges); });
    connect(m_toplevel, &QWaylandXdgToplevel::setMaximized, this, [this] { emit maximizeRequested(true); });
    connect(m_toplevel, &QWaylandXdgToplevel::unsetMaximized, this, [this] { emit maximizeRequested(false); });
    connect(m_toplevel, &QWaylandXdgToplevel::setFullscreen, this,
            [this](QWaylandOutput *output) { m_fullscreenOutput = output; emit fullscreenRequested(true); });
    connect(m_toplevel, &QWaylandXdgToplevel::unsetFullscreen, this,
            [this] { m_fullscreenOutput = nullptr; emit fullscreenRequested(false); });
    connect(m_toplevel, &QWaylandXdgToplevel::setMinimized, this, &ShellSurface::minimizeRequested);
    connect(m_toplevel, &QWaylandXdgToplevel::parentToplevelChanged, this, &ShellSurface::parentSurfaceChanged);
    connect(m_toplevel, &QWaylandXdgToplevel::modalChanged, this, &ShellSurface::modalChanged);
    connect(m_toplevel, &QWaylandXdgToplevel::decorationModeChanged, this, &ShellSurface::decorationChanged);
    if (m_toplevel->xdgSurface()) {
        connect(m_toplevel->xdgSurface(), &QWaylandShellSurface::windowTypeChanged, this,
                &ShellSurface::decorationChanged);
    }

    if (QWaylandSurface *waylandSurface = surface()) {
        // QWaylandSurface outlives its wl_surface resource.  Watching QObject
        // destruction therefore leaves the final application in the Deskbar
        // after its client disconnects.  surfaceDestroyed() tracks the
        // protocol resource lifetime that defines the window's lifetime.
        connect(waylandSurface, &QWaylandSurface::surfaceDestroyed, this, &ShellSurface::closed);
        connect(waylandSurface, &QWaylandSurface::hasContentChanged, this,
                [this, waylandSurface] { emit mappedChanged(waylandSurface->hasContent()); });
    }
}

QWaylandSurface *XdgShellSurface::surface() const
{
    return m_toplevel ? m_toplevel->xdgSurface()->surface() : nullptr;
}

QWaylandOutput *XdgShellSurface::requestedFullscreenOutput() const
{
    return m_fullscreenOutput;
}

QString XdgShellSurface::title() const
{
    return m_toplevel ? m_toplevel->title() : QString();
}

QString XdgShellSurface::applicationId() const
{
    return m_toplevel ? m_toplevel->appId() : QString();
}

qint64 XdgShellSurface::processId() const
{
    QWaylandSurface *waylandSurface = surface();
    QWaylandClient *client = waylandSurface ? waylandSurface->client() : nullptr;
    return client ? client->processId() : 0;
}

bool XdgShellSurface::isMapped() const
{
    QWaylandSurface *waylandSurface = surface();
    return waylandSurface && waylandSurface->hasContent();
}

void XdgShellSurface::handleWindowGeometryRequest(QWaylandXdgSurface *xdgSurface, const QRect &geometry)
{
    if (xdgSurface->property("bqsExplicitWindowGeometry").toBool())
        return;
    xdgSurface->setProperty("bqsExplicitWindowGeometry", true);
    // Qt won't notify us when the requested rectangle equals its fallback.
    if (geometry == xdgSurface->windowGeometry())
        emit xdgSurface->windowGeometryChanged();
}

QRect XdgShellSurface::windowGeometry() const
{
    if (!m_toplevel)
        return {};
    auto *xdg = m_toplevel->xdgSurface();
    const QRect geometry = xdg->windowGeometry();
    // Qt's fallback only uses the toplevel buffer. XDG's default geometry
    // includes any mapped subsurface pixels extending beyond that buffer.
    if (!xdg->property("bqsExplicitWindowGeometry").toBool()) {
        if (auto *view = qobject_cast<SurfaceView *>(xdg->surface()->primaryView()))
            return geometry.united(view->subsurfaceBounds());
    }
    return geometry;
}

QSize XdgShellSurface::minimumSize() const
{
    return m_toplevel ? m_toplevel->minSize() : QSize();
}

QSize XdgShellSurface::maximumSize() const
{
    return m_toplevel ? m_toplevel->maxSize() : QSize();
}

QWaylandSurface *XdgShellSurface::parentSurface() const
{
    if (m_toplevel && m_toplevel->parentToplevel() && m_toplevel->parentToplevel()->xdgSurface())
        return m_toplevel->parentToplevel()->xdgSurface()->surface();
    return nullptr;
}

bool XdgShellSurface::isModal() const
{
    return m_toplevel ? m_toplevel->isModal() : false;
}

bool XdgShellSurface::isDecorated() const
{
    if (!m_toplevel)
        return false;
    if (m_toplevel->decorationMode() == QWaylandXdgToplevel::ClientSideDecoration)
        return false;
    if (QWaylandXdgSurface *xdgSurface = m_toplevel->xdgSurface()) {
        const Qt::WindowType type = xdgSurface->windowType();
        if ((type & Qt::FramelessWindowHint) != 0)
            return false;
        const Qt::WindowType baseType = static_cast<Qt::WindowType>(static_cast<int>(type) & int(Qt::WindowType_Mask));
        if (baseType == Qt::Tool || baseType == Qt::Popup || baseType == Qt::ToolTip
            || baseType == Qt::SplashScreen) {
            return false;
        }
    }
    return true;
}

void XdgShellSurface::configure(const QSize &size, bool active, bool maximized, bool fullscreen,
                                bool resizing)
{
    if (!m_toplevel || size.isEmpty())
        return;

    QList<QWaylandXdgToplevel::State> states;
    if (active)
        states.append(QWaylandXdgToplevel::ActivatedState);
    if (maximized)
        states.append(QWaylandXdgToplevel::MaximizedState);
    /*
     * The fullscreen state is not decoration: a client reads it to decide
     * whether to draw its own, and a game reads it to know the size it was
     * given IS the output.  Sending the size without the state leaves a
     * toolkit drawing a title bar over its own fullscreen content.
     */
    if (fullscreen)
        states.append(QWaylandXdgToplevel::FullscreenState);
    if (resizing)
        states.append(QWaylandXdgToplevel::ResizingState);

    if (m_configureSent && m_configuredSize == size && m_configuredStates == states)
        return;

    m_configuredSize = size;
    m_configuredStates = states;
    m_configureSent = true;
    m_toplevel->sendConfigure(size, states);
}

void XdgShellSurface::forceNextConfigure()
{
    m_configureSent = false;
}

void XdgShellSurface::requestClose()
{
    if (m_toplevel)
        m_toplevel->sendClose();
}

} // namespace bqs
