#include "compositor/SurfaceView.hpp"

#include <QWaylandBufferRef>
#include <QWaylandSurface>
#include <QWaylandXdgShell>

namespace bqs {

SurfaceView::SurfaceView(QWaylandXdgToplevel *toplevel, QObject *parent)
    : QWaylandView(nullptr, parent), m_xdgSurface(toplevel->xdgSurface())
{
    setSurface(m_xdgSurface->surface());
    setPrimary();
}

SurfaceView::SurfaceView(QWaylandXdgPopup *popup, QObject *parent)
    : QWaylandView(nullptr, parent), m_xdgSurface(popup->xdgSurface()), m_popup(popup)
{
    setSurface(m_xdgSurface->surface());
    setPrimary();
}

QWaylandXdgSurface *SurfaceView::xdgSurface() const
{
    return m_xdgSurface;
}

QWaylandXdgPopup *SurfaceView::popup() const
{
    return m_popup;
}

bool SurfaceView::isPopup() const
{
    return !m_popup.isNull();
}

QSize SurfaceView::windowSize() const
{
    if (m_xdgSurface)
        return m_xdgSurface->windowGeometry().size();
    return surface() ? surface()->destinationSize() : QSize();
}

QPoint SurfaceView::windowOffset() const
{
    return m_xdgSurface ? m_xdgSurface->windowGeometry().topLeft() : QPoint();
}

void SurfaceView::setWindowPosition(const QPoint &position)
{
    m_windowPosition = position;
}

QPoint SurfaceView::windowPosition() const
{
    return m_windowPosition;
}

QRect SurfaceView::windowRect() const
{
    return QRect(m_windowPosition, windowSize());
}

QRect SurfaceView::surfaceRect() const
{
    if (!surface())
        return {};
    return QRect(m_windowPosition - windowOffset(), surface()->destinationSize());
}

QPoint SurfaceView::mapToSurface(const QPoint &outputPosition) const
{
    return outputPosition - m_windowPosition + windowOffset();
}

bool SurfaceView::hasContent() const
{
    return surface() && surface()->hasContent() && !surface()->destinationSize().isEmpty();
}

bool SurfaceView::isOpaque()
{
    const QWaylandBufferRef buffer = currentBuffer();
    if (!buffer.hasContent() || !buffer.isSharedMemory())
        return false;

    const QImage image = buffer.image();
    return !image.isNull() && !image.hasAlphaChannel();
}

bool SurfaceView::acceptsInputAt(const QPoint &outputPosition) const
{
    if (!hasContent() || !windowRect().contains(outputPosition))
        return false;

    return surface()->inputRegionContains(mapToSurface(outputPosition));
}

} // namespace bqs
