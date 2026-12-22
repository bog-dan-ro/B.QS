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
        // The role already has the new title. Keep the cached bounds so a
        // shorter tab also repaints the strip it used to cover.
        const QRect previousTab = m_tabRect;
        invalidateTab();
        m_frameDamage |= QRegion(previousTab) | QRegion(tabRect());
        emit titleChanged();
        emit damaged();
    });
    connect(m_shellSurface, &ShellSurface::applicationIdChanged, this, &Window::applicationIdChanged);
    connect(m_shellSurface, &ShellSurface::decorationChanged, this, [this] {
        const QRect previousFrame = frameRect();
        invalidateTab();
        m_frameDamage |= QRegion(previousFrame) | QRegion(frameRect());
        emit damaged();
    });
    connect(m_shellSurface, &ShellSurface::windowGeometryChanged, this, &Window::adoptCommittedSize);
    connect(m_view, &SurfaceView::subsurfaceBoundsChanged, this, &Window::adoptCommittedSize);
    if (QWaylandSurface *surface = m_view->surface()) {
        connect(surface, &QWaylandSurface::destinationSizeChanged, this, &Window::adoptCommittedSize);
        connect(surface, &QWaylandSurface::isOpaqueChanged, this, [this] {
            m_frameDamage |= QRegion(clientRect());
            emit damaged();
        });
        connect(surface, &QWaylandSurface::damaged, this, [this](const QRegion &region) { m_contentDamage |= region; });
        connect(surface, &QWaylandSurface::redraw, this, [this] {
            if (m_view->takePendingCommit())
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
    syncViewPosition();
    m_frameDamage |= QRegion(previousFrame) | QRegion(frameRect());
    emit damaged();
}

QSize Window::size() const
{
    return m_size;
}

void Window::translateForOutput(const QPoint &delta)
{
    if (m_restoreRect.isValid())
        m_restoreRect.translate(delta);
    if (m_fullscreenRestoreRect.isValid())
        m_fullscreenRestoreRect.translate(delta);
    setPosition(m_position + delta);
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
    // A window without decoration IS its client area: no border to draw, and nothing
    // outside the buffer for the compositor to have to fill.
    if (!isDecorated())
        return clientRect();
    return m_decoration->frameRect(clientRect());
}

QRect Window::bodyRect() const
{
    const QRect frame = frameRect();
    if (!isDecorated())
        return frame;
    return QRect(QPoint(frame.left(), frame.top() + m_decoration->tabHeight()), frame.bottomRight());
}

QRect Window::tabRect() const
{
    if (!isDecorated())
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

bool Window::isDecorated() const
{
    if (m_fullscreen)
        return false;
    if (m_shellSurface && !m_shellSurface->isDecorated())
        return false;
    return true;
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
        if (isDecorated()) {
            const QMargins margins = m_decoration->margins();
            setPosition(availableFrameRect.topLeft() + QPoint(margins.left(), margins.top()));
            setTargetSize(m_decoration->clientSizeFor(availableFrameRect.size()));
        } else {
            setPosition(availableFrameRect.topLeft());
            setTargetSize(availableFrameRect.size());
        }
    } else if (m_restoreRect.isValid()) {
        setPosition(m_restoreRect.topLeft());
        setTargetSize(m_restoreRect.size());
    }
    emit damaged();
}

void Window::updateMaximizedGeometry(const QRect &availableFrameRect)
{
    if (!m_maximized)
        return;
    const QMargins margins = isDecorated() ? m_decoration->margins() : QMargins();
    setPosition(availableFrameRect.topLeft() + QPoint(margins.left(), margins.top()));
    setTargetSize(isDecorated() ? m_decoration->clientSizeFor(availableFrameRect.size()) : availableFrameRect.size());
}

bool Window::isFullscreen() const
{
    return m_fullscreen;
}

bool Window::isFullscreenPending() const
{
    return m_fullscreenPending;
}

void Window::setFullscreenPending(bool pending)
{
    m_fullscreenPending = pending;
}

void Window::setFullscreen(bool fullscreen, const QRect &outputRect)
{
    /*
     * The RECTANGLE matters as much as the flag.  A client asks for fullscreen
     * before it has committed its real size -- SDL asks twice -- so the first
     * request makes the window fullscreen at whatever the output is then, and
     * the second is what finally names the mode it wanted.  Returning early on
     * the flag alone left the window at the old output's size on the new
     * output: a 1920x1080 window on a 640x480 screen, whose render target the
     * kernel then refused as larger than the display, so the game drew nothing
     * at all.
     */
    if (m_fullscreen == fullscreen &&
        (!fullscreen || clientRect() == outputRect))
        return;

    const QRect previousFrame = frameRect();
    const bool wasFullscreen = m_fullscreen;

    m_fullscreen = fullscreen;
    if (fullscreen) {
        // Only the FIRST entry records where to go back to; a later one is the
        // output moving under a window that is already fullscreen.
        if (!wasFullscreen)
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
    syncViewPosition();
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
    syncViewPosition();
    m_frameDamage |= QRegion(clientRect());
    emit damaged();
}

QRect Window::presentationRect() const
{
    QRect rect(m_position, committedSize());
    if (m_fullscreen) {
        // Centred where it is smaller than the output.  A buffer larger than
        // the output breaks the protocol; it stays at the corner, clipped.
        const QSize room = m_size - rect.size();
        rect.translate(qMax(0, room.width() / 2), qMax(0, room.height() / 2));
    } else if (m_interactive) {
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

    constexpr qint64 largeResizeArea = 1'000'000;
    constexpr qint64 largeResizeIntervalMs = 100;
    const bool onlySizeChanged = m_configureSent && m_lastConfiguredSize != m_size
            && m_lastConfiguredActive == m_active
            && m_lastConfiguredMaximized == m_maximized
            && m_lastConfiguredFullscreen == m_fullscreen
            && m_lastConfiguredInteractive == m_interactive;
    if (m_interactive && !m_forceConfigure && onlySizeChanged
        && qint64(m_size.width()) * m_size.height() >= largeResizeArea
        && m_lastInteractiveConfigure.isValid()
        && m_lastInteractiveConfigure.elapsed() < largeResizeIntervalMs) {
        return;
    }

    m_shellSurface->configure(m_size, m_active, m_maximized, m_fullscreen, m_interactive);
    if (!m_configureSent || m_lastConfiguredSize != m_size
        || m_lastConfiguredActive != m_active
        || m_lastConfiguredMaximized != m_maximized
        || m_lastConfiguredFullscreen != m_fullscreen
        || m_lastConfiguredInteractive != m_interactive || m_forceConfigure) {
        if (m_interactive)
            m_lastInteractiveConfigure.restart();
        else
            m_lastInteractiveConfigure.invalidate();
        m_lastConfiguredSize = m_size;
        m_lastConfiguredActive = m_active;
        m_lastConfiguredMaximized = m_maximized;
        m_lastConfiguredFullscreen = m_fullscreen;
        m_lastConfiguredInteractive = m_interactive;
        m_configureSent = true;
        m_forceConfigure = false;
    }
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
    m_forceConfigure = true;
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
    if (!isDecorated()) {
        static const QImage nullImage;
        return nullImage;
    }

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

    /*
     * A FULLSCREEN WINDOW'S SIZE IS THE COMPOSITOR'S, NOT THE CLIENT'S.
     *
     * Adopting it here echoed the client's own idea straight back out as a
     * configure, and that is what defeated the exclusive-fullscreen modeset:
     * B.QS switched the screen to 640x480 and told the client so, the client
     * rendered 640x480 for twelve seconds, then SDL declared a window geometry
     * of 1920x1080 -- and B.QS adopted it, configured 1920x1080 back, and only
     * THEN did the client build a 1920x1080 surface for a 640x480 screen, whose
     * render target the kernel refused as larger than the display.
     *
     * The protocol is clear about which way this goes: a compositor tells a
     * fullscreen client what size it gets.  The client's geometry is still
     * recorded above, because the surface's own extent is its business; only
     * the WINDOW's size is not.
     */
    const QSize committed = committedSize();
    if (!m_fullscreen && !m_interactive && !committed.isEmpty() && committed != m_size) {
        const QRect previousFrame = frameRect();
        m_size = committed;
        invalidateTab();
        m_frameDamage |= QRegion(previousFrame) | QRegion(frameRect());
    }
    // A fullscreen buffer of a new size moves the centred surface.
    syncViewPosition();
    emit damaged();
}

void Window::syncViewPosition()
{
    const QRect presentation = m_fullscreen ? presentationRect() : QRect();
    const QPoint position = presentationRect().topLeft();
    m_view->setWindowPosition(position);
    m_shellSurface->setWindowPosition(position);
    if (presentation != m_fullscreenPresentation) {
        // The border fill around the surface changes with it.
        m_fullscreenPresentation = presentation;
        m_frameDamage |= QRegion(clientRect());
    }
}

QRegion Window::takeDamage()
{
    QRegion result = m_frameDamage;
    const QRegion clientRegion(clientRect());

    if (!m_contentDamage.isEmpty() && !m_view->isViewportScaled())
        result |= m_contentDamage.translated(surfaceOrigin()) & clientRegion;
    else if (m_committed || !m_contentDamage.isEmpty())
        // A commit that reported no damage still has to reach the screen, and
        // a viewport-scaled surface's damage is in the wrong coordinates (see
        // SurfaceView::isViewportScaled): a game scaled to the output then
        // repainted only part of it, and the rest of the frame was stale.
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
