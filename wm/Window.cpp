#include "wm/Window.hpp"

#include "compositor/SurfaceView.hpp"

#include <QWaylandSurface>

namespace bqs::wm {

Window::Window(QWaylandXdgToplevel *toplevel, const deco::Decoration *decoration, QObject *parent)
    : QObject(parent), m_toplevel(toplevel), m_decoration(decoration), m_view(new SurfaceView(toplevel, this))
{
    m_size = m_view->windowSize();
    m_view->setWindowPosition(m_position);

    connect(m_toplevel, &QWaylandXdgToplevel::titleChanged, this, [this] {
        const QRect previousTab = tabRect();
        invalidateTab();
        m_frameDamage |= QRegion(previousTab) | QRegion(tabRect());
        emit titleChanged();
        emit damaged();
    });
    connect(m_view->xdgSurface(), &QWaylandXdgSurface::windowGeometryChanged, this,
            &Window::adoptCommittedSize);
    if (QWaylandSurface *surface = m_view->surface()) {
        connect(surface, &QWaylandSurface::destinationSizeChanged, this, &Window::adoptCommittedSize);
        connect(surface, &QWaylandSurface::damaged, this,
                [this](const QRegion &region) { m_contentDamage |= region; });
        connect(surface, &QWaylandSurface::redraw, this, [this] {
            m_committed = true;
            emit damaged();
        });
    }
}

SurfaceView *Window::view() const
{
    return m_view;
}

QWaylandXdgToplevel *Window::toplevel() const
{
    return m_toplevel;
}

QString Window::title() const
{
    return m_toplevel ? m_toplevel->title() : QString();
}

QPoint Window::position() const
{
    return m_position;
}

void Window::setPosition(const QPoint &position)
{
    if (m_position == position)
        return;

    const QRect previousFrame = frameRect();
    m_position = position;
    m_view->setWindowPosition(position);
    m_frameDamage |= QRegion(previousFrame) | QRegion(frameRect());
    emit damaged();
}

QSize Window::size() const
{
    return m_size;
}

QSize Window::committedSize() const
{
    return m_view->windowSize();
}

QRect Window::clientRect() const
{
    return QRect(m_position, m_size);
}

QRect Window::frameRect() const
{
    return m_decoration->frameRect(clientRect());
}

QRect Window::bodyRect() const
{
    const QRect frame = frameRect();
    return QRect(QPoint(frame.left(), frame.top() + m_decoration->tabHeight()), frame.bottomRight());
}

QRect Window::tabRect() const
{
    return m_decoration->tabRect(clientRect(), title());
}

bool Window::isActive() const
{
    return m_active;
}

void Window::setActive(bool active)
{
    if (m_active == active)
        return;

    m_active = active;
    invalidateTab();
    m_frameDamage |= QRegion(tabRect());
    emit damaged();
}

bool Window::isMaximized() const
{
    return m_maximized;
}

void Window::setMaximized(bool maximized, const QRect &availableFrameRect)
{
    if (m_maximized == maximized)
        return;

    m_maximized = maximized;
    if (maximized) {
        m_restoreRect = clientRect();
        const QMargins margins = m_decoration->margins();
        setPosition(availableFrameRect.topLeft() + QPoint(margins.left(), margins.top()));
        setTargetSize(m_decoration->clientSizeFor(availableFrameRect.size()));
    } else if (m_restoreRect.isValid()) {
        setPosition(m_restoreRect.topLeft());
        setTargetSize(m_restoreRect.size());
    }
    emit damaged();
}

bool Window::isInteractive() const
{
    return m_interactive;
}

void Window::setInteractive(bool interactive, Qt::Edges resizeEdges)
{
    m_resizeEdges = interactive ? resizeEdges : Qt::Edges();
    if (m_interactive == interactive)
        return;

    // The size the client last acked stays in force when the drag ends: snapping
    // back to a buffer that is one frame behind would make the window flicker.
    m_interactive = interactive;
    m_frameDamage |= QRegion(clientRect());
    emit damaged();
}

QRect Window::presentationRect() const
{
    QRect rect(m_position, committedSize());
    if (m_interactive) {
        const QRect target = clientRect();
        if (m_resizeEdges & Qt::LeftEdge)
            rect.moveRight(target.right());
        if (m_resizeEdges & Qt::TopEdge)
            rect.moveBottom(target.bottom());
    }
    return rect;
}

QPoint Window::surfaceOrigin() const
{
    return presentationRect().topLeft() - m_view->windowOffset();
}

QSize Window::constrainClientSize(const QSize &size) const
{
    QSize constrained = size;
    if (m_toplevel) {
        const QSize minimum = m_toplevel->minSize();
        const QSize maximum = m_toplevel->maxSize();
        if (minimum.width() > 0)
            constrained.setWidth(qMax(constrained.width(), minimum.width()));
        if (minimum.height() > 0)
            constrained.setHeight(qMax(constrained.height(), minimum.height()));
        if (maximum.width() > 0)
            constrained.setWidth(qMin(constrained.width(), maximum.width()));
        if (maximum.height() > 0)
            constrained.setHeight(qMin(constrained.height(), maximum.height()));
    }
    return QSize(qMax(1, constrained.width()), qMax(1, constrained.height()));
}

void Window::setTargetSize(const QSize &size)
{
    const QSize constrained = constrainClientSize(size);
    if (m_size == constrained)
        return;

    const QRect previousFrame = frameRect();
    m_size = constrained;
    invalidateTab();
    m_frameDamage |= QRegion(previousFrame) | QRegion(frameRect());
    emit damaged();
}

void Window::flushConfigure()
{
    if (!m_toplevel || m_size.isEmpty())
        return;

    QList<QWaylandXdgToplevel::State> states;
    if (m_active)
        states.append(QWaylandXdgToplevel::ActivatedState);
    if (m_maximized)
        states.append(QWaylandXdgToplevel::MaximizedState);
    if (m_interactive)
        states.append(QWaylandXdgToplevel::ResizingState);

    if (m_configureSent && m_configuredSize == m_size && m_configuredStates == states)
        return;

    m_configuredSize = m_size;
    m_configuredStates = states;
    m_configureSent = true;
    m_toplevel->sendConfigure(m_size, states);
}

bool Window::isPlaced() const
{
    return m_placed;
}

void Window::markPlaced()
{
    m_placed = true;
}

void Window::requestConfigure()
{
    m_configureSent = false;
}

deco::Region Window::pressedRegion() const
{
    return m_pressedRegion;
}

void Window::setPressedRegion(deco::Region region)
{
    if (m_pressedRegion == region)
        return;

    m_pressedRegion = region;
    invalidateTab();
    m_frameDamage |= QRegion(tabRect());
    emit damaged();
}

const QImage &Window::tabImage(qreal devicePixelRatio)
{
    const QRect tab = tabRect();
    const QString currentTitle = title();
    if (m_tabImage.isNull() || m_tabSize != tab.size() || m_tabTitle != currentTitle
        || m_tabActive != m_active || m_tabPressedRegion != m_pressedRegion
        || !qFuzzyCompare(m_tabDevicePixelRatio, devicePixelRatio)) {
        m_tabSize = tab.size();
        m_tabTitle = currentTitle;
        m_tabActive = m_active;
        m_tabPressedRegion = m_pressedRegion;
        m_tabDevicePixelRatio = devicePixelRatio;
        m_tabImage = m_decoration->renderTab(m_tabSize, m_tabTitle, m_tabActive,
                                             m_pressedRegion == deco::Region::CloseButton,
                                             m_pressedRegion == deco::Region::ZoomButton, devicePixelRatio);
        ++m_tabRevision;
    }
    return m_tabImage;
}

quint64 Window::tabRevision() const
{
    return m_tabRevision;
}

void Window::sendClose()
{
    if (m_toplevel)
        m_toplevel->sendClose();
}

void Window::adoptCommittedSize()
{
    const QSize committed = committedSize();
    if (!m_interactive && !committed.isEmpty() && committed != m_size) {
        const QRect previousFrame = frameRect();
        m_size = committed;
        invalidateTab();
        m_frameDamage |= QRegion(previousFrame) | QRegion(frameRect());
    }
    emit damaged();
}

QRegion Window::takeDamage()
{
    QRegion result = m_frameDamage;
    const QRegion clientRegion(clientRect());

    if (!m_contentDamage.isEmpty())
        result |= m_contentDamage.translated(surfaceOrigin()) & clientRegion;
    else if (m_committed)
        // A commit that reported no damage still has to reach the screen.
        result |= clientRegion;

    m_frameDamage = QRegion();
    m_contentDamage = QRegion();
    m_committed = false;
    return result;
}

void Window::invalidateTab()
{
    m_tabImage = QImage();
}

} // namespace bqs::wm
