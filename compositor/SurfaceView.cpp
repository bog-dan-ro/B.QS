#include "compositor/SurfaceView.hpp"

#include <QWaylandBufferRef>
#include <QWaylandSurface>

#include <limits>

namespace bqs {
namespace {
quint64 nextViewId = 0;
}

SurfaceView::SurfaceView(QWaylandSurface *surface, QObject *parent) : QWaylandView(nullptr, parent), m_subsurfaceState(subsurfaceStateFor(surface)), m_id(++nextViewId)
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
    return QRect(surfaceOrigin(), surface()->destinationSize());
}

void SurfaceView::setSubsurfacePosition(QWaylandSurface *parent, const QPoint &position)
{
    m_subsurfaceParent = parent;
    m_subsurfacePosition = position;
}

QPoint SurfaceView::surfaceOrigin() const
{
    if (!m_subsurfaceParent)
        return m_windowPosition - windowOffset();

    // Accumulate in 64 bits. Wayland positions are signed 32-bit values and
    // nesting can push an off-screen child past the range of a QPoint.
    qint64 x = 0;
    qint64 y = 0;
    auto *view = this;
    while (view->m_subsurfaceParent) {
        x += view->m_subsurfacePosition.x();
        y += view->m_subsurfacePosition.y();
        const auto *parent = qobject_cast<SurfaceView *>(view->m_subsurfaceParent->primaryView());
        if (!parent)
            break;
        view = parent;
    }
    const QPoint root = view->m_windowPosition - view->windowOffset();
    constexpr qint64 limit = std::numeric_limits<int>::max() / 2;
    return {int(qBound(-limit, x + root.x(), limit)), int(qBound(-limit, y + root.y(), limit))};
}

void SurfaceView::updateSubsurfaceBounds()
{
    QRect bounds;
    const QPoint origin = surfaceOrigin();
    for (SurfaceView *view : subsurfaceTree())
        bounds |= view->surfaceRect().translated(-origin);
    if (bounds != m_subsurfaceBounds) {
        m_subsurfaceBounds = bounds;
        emit subsurfaceBoundsChanged();
    }
}

SurfaceView *SurfaceView::inputViewAt(const QPoint &outputPosition)
{
    if (m_inputTransparent)
        return nullptr;
    const auto tree = subsurfaceTree();
    if (tree.isEmpty())
        return acceptsInputAt(outputPosition) ? this : nullptr;

    for (auto it = tree.crbegin(); it != tree.crend(); ++it) {
        SurfaceView *view = *it;
        if (view == this ? acceptsInputAt(outputPosition)
                         : view->surfaceRect().contains(outputPosition)
                           && view->surface()->inputRegionContains(view->mapToSurface(outputPosition)))
            return view;
    }
    return nullptr;
}

QPoint SurfaceView::mapToSurface(const QPoint &outputPosition) const
{
    return outputPosition - surfaceOrigin();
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

QRect SurfaceView::unscaledSource() const
{
    const QWaylandSurface *s = surface();
    if (!s || s->bufferScale() != 1)
        return {};
    const QRectF source = s->sourceGeometry();
    const QRect pixels = source.toRect();
    return QRectF(pixels) == source && pixels.size() == s->destinationSize() ? pixels : QRect();
}

bool SurfaceView::hasContent() const
{
    return surface() && surface()->hasContent() && !surface()->destinationSize().isEmpty();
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
    if (m_subsurfaceBufferUnchanged)
        return;

    m_hasPendingCommit = true;
    m_pendingDamage |= damage;

    const QRect pixels(QPoint(0, 0), buffer.size());
    QRegion changed;
    if (m_requestedDamage) {
        changed = m_requestedDamage->buffer & pixels;
        const QRegion shown = m_requestedDamage->surface & QRect(QPoint(0, 0), surface()->destinationSize());
        if (!shown.isEmpty()) {
            const QRect source = unscaledSource();
            changed |= source.isEmpty() ? QRegion(pixels) : shown.translated(source.topLeft()) & pixels;
        }
    }
    m_pendingBufferDamage |= changed.isEmpty() ? QRegion(pixels) : changed;
    QWaylandView::bufferCommitted(buffer, damage);
}

bool SurfaceView::takePendingCommit()
{
    return std::exchange(m_hasPendingCommit, false);
}

bool SurfaceView::advance()
{
    // A refused advance (nothing new, or the buffer is locked) keeps the
    // pending damage for the buffer that will eventually be latched.
    if (!QWaylandView::advance())
        return false;
    m_hasPendingCommit = false;
    m_latchedDamage = m_pendingDamage;
    ++m_bufferRevision;
    m_pendingDamage = QRegion();
    m_latchedBufferDamage = std::exchange(m_pendingBufferDamage, {});
    return true;
}

QRegion SurfaceView::currentBufferDamage()
{
    const QRect pixels(QPoint(0, 0), currentBuffer().size());
    return m_latchedBufferDamage.isEmpty() ? QRegion(pixels) : m_latchedBufferDamage & pixels;
}

QRegion SurfaceView::currentSurfaceDamage()
{
    const QRect whole(QPoint(0, 0), surface() ? surface()->destinationSize() : QSize());
    const QRect source = unscaledSource();
    return source.isEmpty() ? QRegion(whole) : currentBufferDamage().translated(-source.topLeft()) & whole;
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
