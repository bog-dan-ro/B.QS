#include "wm/Window.hpp"

#include "compositor/SurfaceView.hpp"

#include <QWaylandSurface>

namespace bqs::wm {

Window::Window(ShellSurface *shellSurface, const deco::Decoration *decoration, QObject *parent)
    : QObject(parent),
      m_shellSurface(shellSurface),
      m_decoration(decoration),
      m_view(new SurfaceView(shellSurface->surface(), this))
{
    m_shellSurface->setParent(this);
    m_view->setWindowGeometry(m_shellSurface->windowGeometry());
    m_size = m_view->windowSize();
    m_view->setWindowPosition(m_position);

    connect(m_shellSurface, &ShellSurface::titleChanged, this, [this] {
        const QRect previousTab = tabRect();
        invalidateTab();
        m_frameDamage |= QRegion(previousTab) | QRegion(tabRect());
        emit titleChanged();
        emit damaged();
    });
    connect(m_shellSurface, &ShellSurface::applicationIdChanged, this, &Window::applicationIdChanged);
    connect(m_shellSurface, &ShellSurface::windowGeometryChanged, this, &Window::adoptCommittedSize);
    if (QWaylandSurface *surface = m_view->surface()) {
        connect(surface, &QWaylandSurface::destinationSizeChanged, this, &Window::adoptCommittedSize);
        connect(surface, &QWaylandSurface::damaged, this, [this](const QRegion &region) { m_contentDamage |= region; });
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

ShellSurface *Window::shellSurface() const
{
    return m_shellSurface;
}

QString Window::title() const
{
    return m_shellSurface->title();
}

QString Window::applicationId() const
{
    return m_shellSurface->applicationId();
}

qint64 Window::processId() const
{
    return m_shellSurface->processId();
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
    m_shellSurface->setWindowPosition(position);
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
    // A fullscreen window IS its client area: no border to draw, and nothing
    // outside the buffer for the compositor to have to fill.
    if (m_fullscreen)
        return clientRect();
    return m_decoration->frameRect(clientRect());
}

QRect Window::bodyRect() const
{
    const QRect frame = frameRect();
    if (m_fullscreen)
        return frame;
    return QRect(QPoint(frame.left(), frame.top() + m_decoration->tabHeight()), frame.bottomRight());
}

QRect Window::tabRect() const
{
    if (m_fullscreen)
        return {};

    const QRect client = clientRect();
    const QString currentTitle = title();
    if (m_tabRect.isNull() || m_tabRectClient != client || m_tabRectTitle != currentTitle) {
        m_tabRectClient = client;
        m_tabRectTitle = currentTitle;
        m_tabRect = m_decoration->tabRect(client, currentTitle);
    }
    return m_tabRect;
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

bool Window::isFullscreen() const
{
    return m_fullscreen;
}

void Window::setFullscreen(bool fullscreen, const QRect &outputRect)
{
    if (m_fullscreen == fullscreen)
        return;

    const QRect previousFrame = frameRect();
    m_fullscreen = fullscreen;
    if (fullscreen) {
        m_fullscreenRestoreRect = clientRect();
        setPosition(outputRect.topLeft());
        setTargetSize(outputRect.size());
    } else if (m_fullscreenRestoreRect.isValid()) {
        setPosition(m_fullscreenRestoreRect.topLeft());
        setTargetSize(m_fullscreenRestoreRect.size());
    }
    // The decoration appears or disappears, which is frame damage even when the
    // client rectangle happens not to move.
    m_frameDamage |= QRegion(previousFrame) | QRegion(frameRect());
    invalidateTab();
    // A client that is already at the output size gets no new size in the
    // configure, and would then never be told it is fullscreen.
    m_shellSurface->forceNextConfigure();
    emit damaged();
}

bool Window::isMinimized() const
{
    return m_minimized;
}

void Window::setMinimized(bool minimized)
{
    if (m_minimized == minimized)
        return;

    m_minimized = minimized;
    m_shellSurface->setMinimized(minimized);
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
    const QSize minimum = m_shellSurface->minimumSize();
    const QSize maximum = m_shellSurface->maximumSize();
    if (minimum.width() > 0)
        constrained.setWidth(qMax(constrained.width(), minimum.width()));
    if (minimum.height() > 0)
        constrained.setHeight(qMax(constrained.height(), minimum.height()));
    if (maximum.width() > 0)
        constrained.setWidth(qMin(constrained.width(), maximum.width()));
    if (maximum.height() > 0)
        constrained.setHeight(qMin(constrained.height(), maximum.height()));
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
    if (m_size.isEmpty())
        return;

    m_shellSurface->configure(m_size, m_active, m_maximized, m_fullscreen, m_interactive);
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
    m_shellSurface->forceNextConfigure();
    emit damaged();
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
    if (m_tabImage.isNull() || m_tabSize != tab.size() || m_tabTitle != currentTitle || m_tabActive != m_active
        || m_tabPressedRegion != m_pressedRegion || !qFuzzyCompare(m_tabDevicePixelRatio, devicePixelRatio)) {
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
    m_shellSurface->requestClose();
}

void Window::adoptCommittedSize()
{
    m_view->setWindowGeometry(m_shellSurface->windowGeometry());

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
