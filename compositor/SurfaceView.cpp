#include "compositor/SurfaceView.hpp"

#include <QWaylandBufferRef>
#include <QWaylandSurface>

namespace bqs {

SurfaceView::SurfaceView(QWaylandSurface *surface, QObject *parent) : QWaylandView(nullptr, parent)
{
    setSurface(surface);
    setPrimary();
    if (surface)
        m_windowGeometry = QRect(QPoint(0, 0), surface->destinationSize());
}

void SurfaceView::setWindowGeometry(const QRect &geometry)
{
    m_windowGeometry = geometry;
}

QSize SurfaceView::windowSize() const
{
    if (m_windowGeometry.isValid())
        return m_windowGeometry.size();
    return surface() ? surface()->destinationSize() : QSize();
}

QPoint SurfaceView::windowOffset() const
{
    return m_windowGeometry.isValid() ? m_windowGeometry.topLeft() : QPoint();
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

bool SurfaceView::isViewportScaled() const
{
    const QWaylandSurface *s = surface();
    return s && isViewportScaled(s->bufferSize(), s->bufferScale(), s->sourceGeometry(), s->destinationSize());
}

bool SurfaceView::isViewportScaled(const QSize &bufferSize, int bufferScale, const QRectF &source,
                                   const QSize &destination)
{
    if (bufferSize.isEmpty() || bufferScale < 1)
        return false;
    const QSizeF surfaceSize = QSizeF(bufferSize) / bufferScale;
    return source != QRectF(QPointF(0, 0), surfaceSize) || QSizeF(destination) != surfaceSize;
}

bool SurfaceView::hasContent() const
{
    return surface() && surface()->hasContent() && !surface()->destinationSize().isEmpty();
}

bool SurfaceView::declaredOpaque() const
{
    return surface() && surface()->isOpaque();
}

bool SurfaceView::isOpaque()
{
    const QWaylandBufferRef buffer = currentBuffer();
    if (!buffer.hasContent())
        return false;
    if (declaredOpaque())
        return true;
    if (!buffer.isSharedMemory()) {
        /*
         * QWaylandBufferRef does not expose an imported buffer's format, and
         * this class cannot reach the one that does: LinuxDmabuf pulls in
         * generated protocol headers that the shell-services test build does
         * not have.  The compositor answers it instead, from the dma-buf
         * description it holds for every buffer it created -- see
         * viewIsOpaque() in Compositor.cpp.  Saying "not proved" here is the
         * safe direction.
         */
        return false;
    }

    const QImage image = buffer.image();
    return !image.isNull() && !image.hasAlphaChannel();
}

void SurfaceView::bufferCommitted(const QWaylandBufferRef &buffer, const QRegion &damage)
{
    m_pendingDamage |= damage;
    QWaylandView::bufferCommitted(buffer, damage);
}

bool SurfaceView::advance()
{
    // A refused advance (nothing new, or the buffer is locked) keeps the
    // pending damage for the buffer that will eventually be latched.
    if (!QWaylandView::advance())
        return false;
    m_latchedDamage = m_pendingDamage;
    ++m_bufferRevision;
    m_pendingDamage = QRegion();
    return true;
}

QRegion SurfaceView::currentDamage()
{
    return m_latchedDamage;
}

bool SurfaceView::acceptsInputAt(const QPoint &outputPosition) const
{
    if (!hasContent() || !windowRect().contains(outputPosition))
        return false;

    return surface()->inputRegionContains(mapToSurface(outputPosition));
}

} // namespace bqs
