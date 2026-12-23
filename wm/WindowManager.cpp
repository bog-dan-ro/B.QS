#include "wm/WindowManager.hpp"

#include "compositor/SurfaceView.hpp"
#include "wm/ShellSurface.hpp"
#include "wm/Window.hpp"

#include <QDebug>
#include <limits>
#include <QWaylandOutput>
#include <QWaylandSurface>
#include <QWaylandXdgShell>
#include <wayland-server-protocol.h>

namespace bqs::wm {
namespace {

constexpr int kCascadeStep = 28;
constexpr int kCascadeCount = 12;
constexpr int kCascadeMargin = 16;
//! How much of a window's frame must stay reachable on the output.
constexpr int kMinimumVisible = 64;

/*
 * GCC 16.2 on sparc64 has been observed to miscompile an inlined copy of this
 * function by assuming QWaylandView::surface() is non-null and deleting the
 * ShellSurface fallback.  Keep the correctly emitted out-of-line form: roles
 * without a QWaylandSurface are valid here (the X11 and test adapters use it).
 */
Q_NEVER_INLINE bool hasMappedContent(Window *window)
{
    SurfaceView *view = window->view();
    return view->surface() ? view->hasContent() : window->shellSurface()->isMapped();
}

} // namespace

WindowManager::WindowManager(const deco::Decoration *decoration, QObject *parent)
    : QObject(parent), m_decoration(decoration)
{
}

void WindowManager::setOutput(QWaylandOutput *output)
{
    m_output = output;
}

void WindowManager::setOutputs(const QList<Output> &outputs, QWaylandOutput *primary)
{
    if (m_outputs == outputs && m_output == primary)
        return;
    const QList<Output> previous = m_outputs;
    if (m_output != primary)
        m_availableFrameRect = {};
    m_outputs = outputs;
    m_output = primary;
    QRect bounds;
    for (const auto &output : outputs)
        bounds |= output.geometry;
    m_outputSize = bounds.size();
    for (Window *window : m_knownWindows) {
        if (!window->isPlaced())
            continue;
        QRect target = outputGeometryAt(window->clientRect().center());
        for (const auto &output : outputs) {
            if (output.output && output.output == window->view()->output()) {
                target = output.geometry;
                for (const auto &old : previous) {
                    if (old.output == output.output) {
                        window->translateForOutput(output.geometry.topLeft() - old.geometry.topLeft());
                        if (old.geometry != output.geometry && output.output == primary)
                            m_availableFrameRect = {};
                        break;
                    }
                }
                break;
            }
        }
        if (window->isFullscreen()) {
            window->setFullscreen(true, target);
        } else if (window->isMaximized()) {
            window->updateMaximizedGeometry(availableFrameRectAt(target.center()));
        } else {
            ensureWindowReachable(window);
        }
    }
    updateViewOutputs();
    for (const auto &output : previous)
        m_damage |= output.geometry;
    m_damage |= bounds;
    emit damaged();
}

QRect WindowManager::outputGeometryAt(const QPoint &point) const
{
    QRect result(QPoint(), m_outputSize);
    qint64 distance = std::numeric_limits<qint64>::max();
    for (const auto &output : m_outputs) {
        const QRect rect = output.geometry;
        const QPoint nearest(qBound(rect.left(), point.x(), rect.right()), qBound(rect.top(), point.y(), rect.bottom()));
        const QPoint delta = nearest - point;
        const qint64 d = qint64(delta.x()) * delta.x() + qint64(delta.y()) * delta.y();
        if (d < distance) {
            result = rect;
            distance = d;
        }
    }
    return result;
}

QRect WindowManager::availableFrameRectAt(const QPoint &point) const
{
    const QRect geometry = outputGeometryAt(point);
    for (const auto &output : m_outputs) {
        if (output.geometry == geometry)
            return output.output == m_output && m_availableFrameRect.isValid() ? m_availableFrameRect : output.available;
    }
    return availableFrameRect();
}

void WindowManager::updateViewOutputs()
{
    const auto assign = [this](SurfaceView *view, const QRect &rect) {
        QWaylandOutput *primary = m_output;
        int largest = 0;
        int preferredScale = 1;
        QSet<QWaylandOutput *> entered;
        for (const auto &output : m_outputs) {
            const QRect intersection = output.geometry & rect;
            const int area = intersection.width() * intersection.height();
            if (!intersection.isEmpty() && output.output) {
                preferredScale = qMax(preferredScale, output.output->scaleFactor());
                entered.insert(output.output);
                if (area > largest) {
                    largest = area;
                    primary = output.output;
                }
            }
        }
        if (QWaylandSurface *surface = view->surface()) {
            if (surface->resource() && wl_resource_get_version(surface->resource()) >= 6
                && m_preferredScales.value(view) != preferredScale) {
                // wl_surface v6 clients use this event in preference to
                // wl_output.scale, including when an output's DPI changes.
                wl_surface_send_preferred_buffer_scale(surface->resource(), preferredScale);
                m_preferredScales[view] = preferredScale;
            }
        }
        entered.remove(primary);
        if (m_extraOutputs.contains(view) && view->output() == primary && m_extraOutputs.value(view) == entered)
            return;
        if (view->surface()) {
            for (auto *output : m_extraOutputs.value(view))
                output->surfaceLeave(view->surface());
        }
        view->setOutput(primary);
        if (view->surface()) {
            for (auto *output : entered)
                output->surfaceEnter(view->surface());
        }
        if (!m_extraOutputs.contains(view))
            connect(view, &QObject::destroyed, this, [this, view] {
                m_extraOutputs.remove(view);
                m_preferredScales.remove(view);
            });
        m_extraOutputs[view] = entered;
    };
    for (Window *window : m_knownWindows)
        assign(window->view(), window->clientRect());
    for (SurfaceView *popup : m_popups)
        assign(popup, popup->surfaceRect());
    if (m_dragIcon)
        assign(m_dragIcon, m_dragIcon->surfaceRect());
}

void WindowManager::setOutputSize(const QSize &size)
{
    m_outputSize = size;
}

QSize WindowManager::outputSize() const
{
    return m_outputSize;
}

void WindowManager::setAvailableFrameRect(const QRect &rect)
{
    if (m_availableFrameRect == rect)
        return;

    m_availableFrameRect = rect;
    for (Window *window : m_knownWindows) {
        if (window->isMaximized() && window->view()->output() == m_output)
            window->updateMaximizedGeometry(rect);
    }
    emit damaged();
}

void WindowManager::setOutputModeRequester(std::function<bool(const QSize &)> requester)
{
    m_outputModeRequester = std::move(requester);
}

/*
 * EXCLUSIVE FULLSCREEN ASKS THE HARDWARE FIRST -- BUT ONLY ONCE IT CAN.
 *
 * A client is sized for the mode it wants before it asks to go fullscreen: SDL
 * creates the window at the game's chosen resolution and only then requests it,
 * so the size it had before is the mode it is really asking for.  Wayland gives
 * it no way to say so -- xdg_toplevel::set_fullscreen carries no size, and the
 * protocol's model is that the compositor hands out the output's own mode --
 * and that model scales the game instead of switching the screen, which on
 * fill-rate-bound hardware is the whole game.
 *
 * The request can arrive BEFORE the client has committed anything, and then
 * there is no size to read: measured, SDL asks once with everything unknown
 * (QSize(-1,-1)) and again after its first commit with 640x480.  Answering the
 * first one grants fullscreen at the CURRENT output, SDL adopts that size for
 * good, and the later switch to 640x480 arrives too late to change its mind --
 * leaving a 1920x1080 client on a 640x480 screen, whose render target the
 * kernel rightly refuses as larger than the display.
 *
 * So an unanswerable request is remembered, not guessed at, and applied when
 * the window maps.  By then the size is known, the mode is set BEFORE
 * fullscreen is granted, and the client computes its fullscreen size against an
 * output that is already the one it asked for.
 */
void WindowManager::applyFullscreen(Window *window, bool fullscreen)
{
    if (!window)
        return;

    if (fullscreen && (window->committedSize().isEmpty() || !hasMappedContent(window))) {
        window->setFullscreenPending(true);
        // Still answer the client, as the protocol requires.
        window->requestConfigure();
        return;
    }
    window->setFullscreenPending(false);

    /*
     * The mode switch is OPT-IN, and that is a measured decision rather than
     * timidity.  Composited exclusive fullscreen works and is fast: the
     * compositor stops drawing the desktop, the other windows and the shell,
     * and Quake III measured 24.3 fps at 1024x768 with B.QS using no
     * appreciable CPU.  Switching the CRTC to the game's own mode on top of
     * that is worth real fill rate on this hardware -- but a client cannot ask
     * for a mode in Wayland (xdg_toplevel::set_fullscreen carries no size), so
     * B.QS infers one from the size the client had, and SDL does not hold still
     * for that: it re-declares its window geometry after the switch and ends up
     * building a surface for the mode that went away.
     *
     * Until that is settled -- requirements.md says it may need a B.QS-specific
     * protocol, and it is right -- the default is the arm that works.
     * BQS_FULLSCREEN_MODESET=1 enables the switch for working on it.
     */
    static const bool modesetEnabled = qEnvironmentVariableIntValue("BQS_FULLSCREEN_MODESET") > 0;

    if (m_outputModeRequester && modesetEnabled && m_outputs.size() <= 1)
        m_outputModeRequester(fullscreen ? window->committedSize() : QSize());

    QRect output = outputGeometryAt(window->isPlaced() ? window->clientRect().center() : m_pointerPosition);
    if (QWaylandOutput *requested = window->shellSurface()->requestedFullscreenOutput()) {
        for (const auto &candidate : m_outputs) {
            if (candidate.output == requested)
                output = candidate.geometry;
        }
    }

    qInfo() << "B.QS fullscreen" << fullscreen << "for" << window->title()
            << "at" << window->committedSize() << "-> output" << output;
    window->setFullscreen(fullscreen, output);
    if (fullscreen) {
        raise(window);
        activate(window);
    }
    updateFullscreenState();
}

bool WindowManager::hasFullscreenWindow() const
{
    for (const Window *window : m_windows) {
        if (window && window->isFullscreen())
            return true;
    }
    return false;
}

void WindowManager::updateFullscreenState()
{
    const bool active = hasFullscreenWindow();
    if (m_fullscreenActive != active) {
        m_fullscreenActive = active;
        emit fullscreenChanged(m_fullscreenActive);
    }
}

QRect WindowManager::availableFrameRect() const
{
    if (m_availableFrameRect.isValid())
        return m_availableFrameRect;
    return QRect(QPoint(0, 0), m_outputSize);
}

Window *WindowManager::addWindow(ShellSurface *shellSurface)
{
    auto *window = new Window(shellSurface, m_decoration, this);
    window->view()->setOutput(m_output);
    m_knownWindows.insert(window);

    connect(window, &Window::damaged, this, &WindowManager::damaged);
    connect(window, &Window::titleChanged, this, &WindowManager::windowListChanged);
    connect(window, &Window::applicationIdChanged, this, &WindowManager::windowListChanged);
    connect(shellSurface, &ShellSurface::mappedChanged, this,
            [this, window](bool mapped) { mapped ? mapWindow(window) : unmapWindow(window); });
    connect(shellSurface, &ShellSurface::closed, this, [this, window] { removeWindow(window); });
    // A client that goes away takes its window with it, whichever protocol it
    // spoke; XWayland destroys a surface without unmapping the X window first.
    connect(window->view(), &QWaylandView::surfaceDestroyed, this, [this, window] { removeWindow(window); });
    connect(shellSurface, &ShellSurface::moveRequested, this, [this, window] { beginMove(window, m_pointerPosition); });
    connect(shellSurface, &ShellSurface::resizeRequested, this,
            [this, window](Qt::Edges edges) { beginResize(window, m_pointerPosition, edges); });
    connect(shellSurface, &ShellSurface::maximizeRequested, this,
            [this, window](bool maximized) { window->setMaximized(maximized, availableFrameRectAt(window->clientRect().center())); });
    connect(shellSurface, &ShellSurface::minimizeRequested, this, [this, window] { setMinimized(window, true); });
    connect(shellSurface, &ShellSurface::fullscreenRequested, this,
            [this, window](bool fullscreen) {
                /*
                 * A fullscreen window has to be the front one, or the
                 * compositor's occlusion walk finds something above it and
                 * keeps compositing the desktop underneath -- which is the
                 * whole cost this exists to remove.
                 */
                /*
                 * EXCLUSIVE FULLSCREEN ASKS THE HARDWARE FIRST.
                 *
                 * A client is sized for the mode it wants before it asks to go
                 * fullscreen -- SDL creates the window at the game's chosen
                 * resolution and only then requests it -- so the size it had
                 * before is the mode it is really asking for.  Wayland has no
                 * way for it to say so: xdg_toplevel::set_fullscreen carries no
                 * size, and the protocol's model is that the compositor hands
                 * out the output's own mode.
                 *
                 * That model scales the game instead of switching the screen,
                 * and on fill-rate-bound hardware the difference is the whole
                 * game: rendering 640x480 into a 640x480 CRTC is not the same
                 * workload as rendering it into a 1024x768 one.  So offer the
                 * mode, and if the connector has it, the client gets a real
                 * screen at its own resolution.
                 *
                 * A connector without that mode simply keeps the current one
                 * and the client is composited fullscreen, which is the
                 * documented fallback rather than a failure.
                 */
                applyFullscreen(window, fullscreen);
            });
    // A state request this window manager does not implement is still answered
    // with a plain configure, which is what the protocol asks for.
    connect(shellSurface, &ShellSurface::stateRequestUnhandled, this, [window] { window->requestConfigure(); });

    if (hasMappedContent(window))
        mapWindow(window);
    return window;
}

void WindowManager::removeWindow(Window *window)
{
    if (!window || !m_knownWindows.remove(window))
        return;

    /*
     * A fullscreen window taking the screen's mode with it is the failure the
     * user cannot fix: the client is gone, so nothing will ever ask for the
     * desktop mode back, and the desktop is left at the game's resolution -- or
     * on a mode the monitor reports as out of range.  Crashing counts, which is
     * why this does not live in the unset-fullscreen path.
     *
     * It does not live in unmapWindow() either, and that cost a debugging
     * session: a client that is merely RESIZING has no content for a moment and
     * unmaps, so the desktop mode came back mid-game, the client resized itself
     * to it, asked for fullscreen again, and the mode bounced between 640x480
     * and 1920x1080 for as long as the game ran.  Only a window that is really
     * going away gives the mode back.
     */
    if (window->isFullscreen() && m_outputModeRequester
        && qEnvironmentVariableIntValue("BQS_FULLSCREEN_MODESET") > 0)
        m_outputModeRequester(QSize());

    unmapWindow(window, true);
    window->deleteLater();
}

void WindowManager::mapWindow(Window *window)
{
    if (!window || !m_knownWindows.contains(window) || m_creationOrder.contains(window))
        return;

    window->setMinimized(false);
    m_windows.append(window);
    m_creationOrder.append(window);
    m_focusOrder.append(window);
    activate(window);

    // The size is known now, so a fullscreen request that could not be answered
    // before the first commit can be.
    if (window->isFullscreenPending())
        applyFullscreen(window, true);
}

void WindowManager::unmapWindow(Window *window, bool removing)
{
    if (!window)
        return;

    const QRect paintedFrame = m_paintedFrames.take(window);
    const bool wasVisible = m_windows.removeOne(window);
    const bool wasListed = m_creationOrder.removeOne(window);
    m_focusOrder.removeOne(window);
    m_windowCycle.removeOne(window);
    if (!wasVisible && !wasListed)
        return;

    if (m_grabWindow == window) {
        if (removing) {
            // The Wayland role may already be gone. Do not touch the window
            // while dropping a grab during surface destruction.
            m_interaction = Interaction::None;
            m_grabWindow = nullptr;
            m_grabRegion = deco::Region::None;
            m_grabEdges = {};
        } else {
            cancelInteraction();
        }
    }

    if (wasVisible) {
        /*
         * Damage what was PAINTED, not only what the role describes now.
         * SDL destroys its decoration role before the surface unmaps, at
         * which point Window::frameRect() has already collapsed to the client
         * rectangle.  Using only that rectangle clears the client but leaves
         * the old tab and border burned into the scanout buffer.
         */
        m_damage |= QRegion(paintedFrame);
        if (!removing)
            m_damage |= QRegion(window->frameRect());
        updateFullscreenState();
    }

    if (m_activeWindow == window) {
        m_activeWindow = nullptr;
        if (!removing)
            window->setActive(false);
        if (!m_windows.isEmpty()) {
            activate(m_windows.last());
        } else {
            emit keyboardFocusRequested(nullptr);
            emit activeWindowChanged(nullptr);
            emit windowListChanged();
            emit damaged();
        }
        return;
    }

    emit windowListChanged();
    emit damaged();
}

SurfaceView *WindowManager::addPopup(QWaylandXdgPopup *popup)
{
    auto *view = new SurfaceView(popup->xdgSurface()->surface(), this);
    view->setOutput(m_output);
    view->setWindowGeometry(popup->xdgSurface()->windowGeometry());
    m_popups.append(view);
    m_popupShells.insert(view, popup);
    connect(view, &QWaylandView::surfaceDestroyed, this, [this, view] { removePopup(view); });
    // Destroying the xdg_popup dismisses and unmaps the popup, whether or not
    // the client keeps its wl_surface; the role object is gone either way.
    connect(popup, &QObject::destroyed, this, [this, view] { removePopup(view); });
    // The view is the context of both, so they cannot outlive it: the
    // xdg_surface and the wl_surface can each outlast the popup.
    QWaylandXdgSurface *xdgSurface = popup->xdgSurface();
    connect(xdgSurface, &QWaylandXdgSurface::windowGeometryChanged, view, [this, view, xdgSurface] {
        m_damage |= QRegion(view->surfaceRect());
        view->setWindowGeometry(xdgSurface->windowGeometry());
        m_damage |= QRegion(view->surfaceRect());
        emit damaged();
    });
    if (QWaylandSurface *surface = view->surface()) {
        connect(surface, &QWaylandSurface::redraw, view, [this, view] {
            m_damage |= QRegion(view->surfaceRect());
            emit damaged();
        });
    }
    emit damaged();
    return view;
}

SurfaceView *WindowManager::addUnmanagedSurface(QWaylandSurface *surface, const QPoint &position)
{
    auto *view = new SurfaceView(surface, this);
    view->setOutput(m_output);
    view->setWindowPosition(position);
    m_popups.append(view);
    connect(view, &QWaylandView::surfaceDestroyed, this, [this, view] { removePopup(view); });
    if (surface) {
        connect(surface, &QWaylandSurface::redraw, this, [this, view] {
            m_damage |= QRegion(view->surfaceRect());
            emit damaged();
        });
    }
    emit damaged();
    return view;
}

void WindowManager::setUnmanagedPosition(SurfaceView *view, const QPoint &position)
{
    if (!view || view->windowPosition() == position)
        return;

    m_damage |= QRegion(view->surfaceRect());
    view->setWindowPosition(position);
    m_damage |= QRegion(view->surfaceRect());
    emit damaged();
}

void WindowManager::removePopup(SurfaceView *view)
{
    if (!m_popups.removeOne(view))
        return;

    m_damage |= QRegion(view->surfaceRect());
    m_popupShells.remove(view);
    m_popupGrabs.remove(view);
    view->deleteLater();
    emit damaged();
}

void WindowManager::setDragIcon(QWaylandSurface *surface, const QPoint &pointer)
{
    if (m_dragIcon) {
        m_damage |= QRegion(m_dragIcon->surfaceRect());
        delete m_dragIcon;
        emit damaged();
    }
    m_dragIconOffset = {};
    if (!surface)
        return;

    auto *view = new SurfaceView(surface, this);
    m_dragIcon = view;
    view->setOutput(m_output);
    view->setWindowPosition(pointer);
    connect(view, &QWaylandView::surfaceDestroyed, this, [this] { setDragIcon(nullptr); });
    // How the client says which point of the picture is the pointer's.
    connect(surface, &QWaylandSurface::offsetForNextFrame, view, [this, view](const QPoint &offset) {
        m_dragIconOffset += offset;
        setUnmanagedPosition(view, view->windowPosition() + offset);
    });
    connect(surface, &QWaylandSurface::redraw, view, [this, view] {
        m_damage |= QRegion(view->surfaceRect());
        emit damaged();
    });
}

void WindowManager::moveDragIcon(const QPoint &pointer)
{
    setUnmanagedPosition(m_dragIcon, pointer + m_dragIconOffset);
}

SurfaceView *WindowManager::dragIcon() const
{
    return m_dragIcon;
}

const QList<Window *> &WindowManager::windows() const
{
    return m_windows;
}

const QList<Window *> &WindowManager::windowsInCreationOrder() const
{
    return m_creationOrder;
}

const QList<SurfaceView *> &WindowManager::popups() const
{
    return m_popups;
}

Window *WindowManager::activeWindow() const
{
    return m_activeWindow;
}

bool WindowManager::cycleWindows(bool reverse)
{
    if (m_windowCycle.isEmpty())
        m_windowCycle = m_focusOrder;

    const qsizetype count = m_windowCycle.size();
    qsizetype index = m_windowCycle.indexOf(m_activeWindow.data());
    if (index < 0 && reverse)
        index = 0;

    for (qsizetype step = 0; step < count; ++step) {
        index = (index + count + (reverse ? -1 : 1)) % count;
        Window *window = m_windowCycle.at(index);
        // The dialog has its own entry. Skip its blocked parent so a second
        // Tab can move on from the dialog to another window.
        if (window->isMinimized() || findModalChild(window))
            continue;
        if (window != m_activeWindow) {
            dismissPopupGrabAt({}, true);
            focusWindow(window);
        }
        return true;
    }
    return false;
}

void WindowManager::endWindowCycle()
{
    m_windowCycle.clear();
}

Window *WindowManager::windowForSurface(const QWaylandSurface *surface) const
{
    if (!surface)
        return nullptr;
    for (Window *window : m_windows) {
        if (window->view()->surface() == surface)
            return window;
    }
    for (Window *window : m_knownWindows) {
        if (window->view()->surface() == surface)
            return window;
    }
    return nullptr;
}

Window *WindowManager::parentOf(const Window *window) const
{
    if (!window || !window->shellSurface())
        return nullptr;
    if (ShellSurface *parentRole = window->shellSurface()->parentShellSurface()) {
        for (Window *w : m_windows) {
            if (w->shellSurface() == parentRole)
                return w;
        }
        for (Window *w : m_knownWindows) {
            if (w->shellSurface() == parentRole)
                return w;
        }
    }
    return windowForSurface(window->shellSurface()->parentSurface());
}

bool WindowManager::isDescendantOf(const Window *window, const Window *ancestor) const
{
    if (!window || !ancestor || window == ancestor)
        return false;
    const Window *curr = parentOf(window);
    int depth = 0;
    while (curr && depth++ < 32) {
        if (curr == ancestor)
            return true;
        curr = parentOf(curr);
    }
    return false;
}

QList<Window *> WindowManager::transientDescendants(const Window *window) const
{
    QList<Window *> descendants;
    if (!window)
        return descendants;
    for (Window *w : m_creationOrder) {
        if (isDescendantOf(w, window))
            descendants.append(w);
    }
    return descendants;
}

Window *WindowManager::findModalChild(const Window *window) const
{
    if (!window)
        return nullptr;
    for (auto it = m_windows.crbegin(); it != m_windows.crend(); ++it) {
        Window *candidate = *it;
        if (candidate != window && candidate->shellSurface() && candidate->shellSurface()->isModal()) {
            if (isDescendantOf(candidate, window))
                return candidate;
            if (candidate->processId() > 0 && candidate->processId() == window->processId()
                && parentOf(candidate) == nullptr) {
                return candidate;
            }
        }
    }
    return nullptr;
}

void WindowManager::activate(Window *window)
{
    endWindowCycle();
    focusWindow(window);
}

void WindowManager::focusWindow(Window *window)
{
    if (window && window->isMinimized()) {
        window->setMinimized(false);
        if (!m_windows.contains(window))
            m_windows.append(window);
        for (Window *descendant : transientDescendants(window)) {
            descendant->setMinimized(false);
            if (!m_windows.contains(descendant))
                m_windows.append(descendant);
        }
        updateFullscreenState();
    }

    if (window) {
        Window *target = window;
        if (Window *modal = findModalChild(window))
            target = modal;

        raise(target);

        if (m_activeWindow == target)
            return;

        if (m_activeWindow)
            m_activeWindow->setActive(false);

        m_activeWindow = target;
        m_focusOrder.removeOne(target);
        m_focusOrder.prepend(target);
        target->setActive(true);

        m_damage |= QRegion(target->frameRect());

        emit keyboardFocusRequested(target->view());
        emit activeWindowChanged(target);
        emit windowListChanged();
        emit damaged();
        return;
    }

    if (m_activeWindow)
        m_activeWindow->setActive(false);
    m_activeWindow = nullptr;
    emit keyboardFocusRequested(nullptr);
    emit activeWindowChanged(nullptr);
    emit windowListChanged();
    emit damaged();
}

bool WindowManager::activateMinimizedForProcess(qint64 processId)
{
    if (processId <= 0)
        return false;

    for (auto it = m_creationOrder.crbegin(); it != m_creationOrder.crend(); ++it) {
        Window *window = *it;
        if (window->isMinimized() && window->processId() == processId) {
            activate(window);
            return true;
        }
    }
    return false;
}

void WindowManager::setMinimized(Window *window, bool minimized)
{
    if (!window || !m_knownWindows.contains(window) || !m_creationOrder.contains(window)
        || window->isMinimized() == minimized) {
        return;
    }

    if (!minimized) {
        activate(window);
        return;
    }

    if (m_grabWindow == window)
        cancelInteraction();

    const QList<Window *> descendants = transientDescendants(window);

    m_damage |= QRegion(window->frameRect());
    m_windows.removeOne(window);
    window->setMinimized(true);

    for (Window *descendant : descendants) {
        if (!descendant->isMinimized()) {
            m_damage |= QRegion(descendant->frameRect());
            m_windows.removeOne(descendant);
            descendant->setMinimized(true);
        }
    }

    updateFullscreenState();

    if (m_activeWindow == window || descendants.contains(m_activeWindow.data())) {
        m_activeWindow = nullptr;
        window->setActive(false);
        for (Window *descendant : descendants)
            descendant->setActive(false);

        if (!m_windows.isEmpty()) {
            activate(m_windows.last());
            return;
        }
        emit keyboardFocusRequested(nullptr);
        emit activeWindowChanged(nullptr);
    }

    emit windowListChanged();
    emit damaged();
}

void WindowManager::raise(Window *window)
{
    if (!window || m_windows.isEmpty())
        return;

    Window *root = window;
    int depth = 0;
    while (Window *p = parentOf(root)) {
        if (++depth > 32)
            break;
        root = p;
    }

    QList<Window *> family;
    for (Window *w : std::as_const(m_windows)) {
        if (w == root || isDescendantOf(w, root))
            family.append(w);
    }

    if (family.isEmpty())
        return;

    QList<Window *> toRaise;
    toRaise.append(window);
    for (Window *descendant : transientDescendants(window)) {
        if (m_windows.contains(descendant))
            toRaise.append(descendant);
    }

    for (Window *w : toRaise)
        family.removeOne(w);
    family.append(toRaise);

    for (Window *w : family)
        m_windows.removeOne(w);
    m_windows.append(family);

    for (Window *w : family)
        m_damage |= QRegion(w->frameRect());
    emit damaged();
}

WindowManager::Hit WindowManager::hitTest(const QPoint &position, const Window *ignored) const
{
    for (auto it = m_popups.crbegin(); it != m_popups.crend(); ++it) {
        if (auto *target = (*it)->inputViewAt(position))
            return { nullptr, target, deco::Region::Client };
    }

    for (auto it = m_windows.crbegin(); it != m_windows.crend(); ++it) {
        Window *window = *it;
        if (window == ignored)
            continue;
        if (!window->isDecorated()) {
            if (window->clientRect().contains(position)) {
                auto *view = window->view();
                if (auto *target = view->surface() ? view->inputViewAt(position) : view)
                    return { window, target, deco::Region::Client };
            }
            continue;
        }

        const deco::Region region = m_decoration->hitTest(window->clientRect(), window->title(), position);
        if (region == deco::Region::None)
            continue;
        if (region == deco::Region::Client) {
            // A surface with a restricted input region is transparent to the
            // pointer: keep looking underneath it.
            auto *view = window->view();
            if (auto *target = view->surface() ? view->inputViewAt(position) : view)
                return { window, target, deco::Region::Client };
            continue;
        }
        return { window, nullptr, region };
    }

    return {};
}

void WindowManager::registerPopupGrab(wl_client *client)
{
    if (!client)
        return;

    // The grab request immediately follows get_popup, so the newest unmatched
    // xdg popup belonging to this client is the one taking the grab.
    for (auto it = m_popups.crbegin(); it != m_popups.crend(); ++it) {
        SurfaceView *view = *it;
        if (m_popupGrabs.contains(view) || !m_popupShells.contains(view) || !view->surface())
            continue;
        if (view->surface()->waylandClient() == client) {
            m_popupGrabs.insert(view);
            return;
        }
    }
}

bool WindowManager::dismissPopupGrabAt(const QPoint &position, bool compositorTarget)
{
    SurfaceView *grabView = nullptr;
    QWaylandXdgPopup *grabPopup = nullptr;

    for (auto it = m_popups.crbegin(); it != m_popups.crend(); ++it) {
        SurfaceView *view = *it;
        QWaylandXdgPopup *popup = m_popupShells.value(view);
        if (!popup || !m_popupGrabs.contains(view) || !view->hasContent())
            continue;
        grabView = view;
        grabPopup = popup;
        break;
    }

    if (!grabPopup)
        return false;

    if (!compositorTarget) {
        const Hit target = hitTest(position);
        if (target.view && target.view->surface() && grabView->surface()
            && target.view->surface()->client() == grabView->surface()->client()) {
            return false;
        }
    }

    grabPopup->sendPopupDone();
    return true;
}

Qt::CursorShape WindowManager::cursorShape(const QPoint &position) const
{
    if (m_interaction == Interaction::Resize)
        return deco::cursorShapeForEdges(m_grabEdges);
    if (m_interaction != Interaction::None)
        return Qt::ArrowCursor;

    return deco::cursorShape(hitTest(position).region);
}

bool WindowManager::isInteracting() const
{
    return m_interaction != Interaction::None;
}

bool WindowManager::pointerPress(const QPoint &position, Qt::MouseButton button)
{
    m_pointerPosition = position;
    if (m_interaction != Interaction::None)
        return true;

    const Hit hit = hitTest(position);
    if (hit.window) {
        if (Window *modal = findModalChild(hit.window)) {
            activate(modal);
            return true;
        }
        activate(hit.window);
    }

    if (hit.region == deco::Region::Client || hit.region == deco::Region::None)
        return hit.window == nullptr && hit.view == nullptr;

    if (button != Qt::LeftButton)
        return true;

    switch (hit.region) {
    case deco::Region::Tab:
        beginMove(hit.window, position);
        break;
    case deco::Region::CloseButton:
    case deco::Region::ZoomButton:
        m_interaction = Interaction::Button;
        m_grabWindow = hit.window;
        m_grabRegion = hit.region;
        hit.window->setPressedRegion(hit.region);
        break;
    default:
        beginResize(hit.window, position, deco::resizeEdges(hit.region));
        break;
    }

    return true;
}

bool WindowManager::pointerMove(const QPoint &position)
{
    m_pointerPosition = position;

    switch (m_interaction) {
    case Interaction::Move:
        updateMove(position);
        return true;
    case Interaction::Resize:
        updateResize(position);
        return true;
    case Interaction::Button:
        if (m_grabWindow) {
            const deco::Region region =
                    m_decoration->hitTest(m_grabWindow->clientRect(), m_grabWindow->title(), position);
            m_grabWindow->setPressedRegion(region == m_grabRegion ? m_grabRegion : deco::Region::None);
        }
        return true;
    case Interaction::None:
        return false;
    }

    return false;
}

bool WindowManager::pointerRelease(const QPoint &position, Qt::MouseButton button)
{
    m_pointerPosition = position;
    if (m_interaction == Interaction::None)
        return false;

    if (button != Qt::LeftButton)
        return true;

    if (m_interaction == Interaction::Button && m_grabWindow && m_grabWindow->pressedRegion() == m_grabRegion) {
        Window *window = m_grabWindow;
        if (m_grabRegion == deco::Region::CloseButton)
            window->sendClose();
        else if (m_grabRegion == deco::Region::ZoomButton)
            window->setMaximized(!window->isMaximized(), availableFrameRectAt(window->clientRect().center()));
    }

    finishInteraction();
    return true;
}

void WindowManager::cancelInteraction()
{
    finishInteraction();
}

void WindowManager::updateForFrame()
{
    /*
     * QWaylandSurface can lose its resource without emitting
     * hasContentChanged(). Reconcile with the role's current state before the
     * shell reads the window list, otherwise the final closed application can
     * remain in the Deskbar even though it is no longer composited.
     */
    const QList<Window *> knownWindows = m_knownWindows.values();
    for (Window *window : knownWindows) {
        if (hasMappedContent(window))
            mapWindow(window);
        else
            unmapWindow(window);
    }

    placePendingWindows();
    for (Window *window : std::as_const(m_creationOrder))
        ensureWindowReachable(window);
    updatePopupPositions();

    // Minimized windows still need the configure that removes activation.
    for (Window *window : std::as_const(m_creationOrder))
        window->flushConfigure();
}

QRegion WindowManager::takeDamage()
{
    QRegion result = m_damage;
    m_damage = QRegion();
    for (Window *window : std::as_const(m_windows)) {
        result |= window->takeDamage();
        m_paintedFrames.insert(window, window->frameRect());
    }
    return result;
}

void WindowManager::beginMove(Window *window, const QPoint &position)
{
    if (!window)
        return;

    m_interaction = Interaction::Move;
    m_grabWindow = window;
    m_grabRegion = deco::Region::Tab;
    m_grabEdges = {};

    if (!window->isPlaced()) {
        const QSize size = window->size().isValid() && !window->size().isEmpty()
                ? window->size()
                : window->committedSize();
        if (!size.isEmpty()) {
            const QPoint origin = position - QPoint(size.width() / 2, qMin(size.height() / 2, 16));
            window->setPosition(origin);
            window->markPlaced();
        }
    }

    m_grabOrigin = position;
    m_grabRect = window->clientRect();
}

void WindowManager::beginResize(Window *window, const QPoint &position, Qt::Edges edges)
{
    if (!window || edges == Qt::Edges())
        return;

    m_interaction = Interaction::Resize;
    m_grabWindow = window;
    m_grabRegion = m_decoration->hitTest(window->clientRect(), window->title(), position);
    m_grabOrigin = position;
    m_grabRect = window->clientRect();
    m_grabEdges = edges;
    window->setInteractive(true, edges);
}

void WindowManager::updateMove(const QPoint &position)
{
    if (!m_grabWindow)
        return;

    if (!m_grabWindow->isPlaced()) {
        const QSize size = m_grabWindow->size().isValid() && !m_grabWindow->size().isEmpty()
                ? m_grabWindow->size()
                : m_grabWindow->committedSize();
        if (!size.isEmpty()) {
            const QPoint origin = position - QPoint(size.width() / 2, qMin(size.height() / 2, 16));
            m_grabWindow->setPosition(origin);
            m_grabWindow->markPlaced();
            m_grabOrigin = position;
            m_grabRect = m_grabWindow->clientRect();
        }
    }

    const QPoint delta = position - m_grabOrigin;
    m_grabWindow->setPosition(constrainFramePosition(m_grabWindow, m_grabRect.topLeft() + delta));
}

void WindowManager::updateResize(const QPoint &position)
{
    if (!m_grabWindow)
        return;

    const QPoint delta = position - m_grabOrigin;
    QRect rect = m_grabRect;
    if (m_grabEdges & Qt::LeftEdge)
        rect.setLeft(m_grabRect.left() + delta.x());
    if (m_grabEdges & Qt::RightEdge)
        rect.setRight(m_grabRect.right() + delta.x());
    if (m_grabEdges & Qt::TopEdge)
        rect.setTop(m_grabRect.top() + delta.y());
    if (m_grabEdges & Qt::BottomEdge)
        rect.setBottom(m_grabRect.bottom() + delta.y());

    const QSize size = m_grabWindow->constrainClientSize(rect.size());
    QPoint origin = rect.topLeft();
    if (m_grabEdges & Qt::LeftEdge)
        origin.setX(m_grabRect.right() + 1 - size.width());
    if (m_grabEdges & Qt::TopEdge)
        origin.setY(m_grabRect.bottom() + 1 - size.height());

    m_grabWindow->setPosition(origin);
    m_grabWindow->setTargetSize(size);
}

void WindowManager::finishInteraction()
{
    if (m_grabWindow) {
        m_grabWindow->setInteractive(false);
        m_grabWindow->setPressedRegion(deco::Region::None);
    }

    m_interaction = Interaction::None;
    m_grabWindow = nullptr;
    m_grabRegion = deco::Region::None;
    m_grabEdges = {};
    emit damaged();
}

void WindowManager::placePendingWindows()
{
    for (Window *window : std::as_const(m_windows)) {
        if (window->isPlaced())
            continue;

        if (window == m_grabWindow) {
            window->markPlaced();
            continue;
        }

        /*
         * A fullscreen window is already where it belongs.  Cascading it costs
         * more than a cosmetic offset: the compositor only gives the output to
         * a client whose presented rectangle CONTAINS the output, and a window
         * nudged to (21,46) does not, so a game came up fullscreen-sized,
         * offset, and with the desktop and the Deskbar still being composited
         * behind it.  Mark it placed so nothing tries again later.
         */
        if (window->isFullscreen()) {
            window->markPlaced();
            continue;
        }

        const QSize committed = window->committedSize();
        if (committed.isEmpty())
            continue;

        const bool decorated = window->isDecorated();
        const QMargins margins = decorated ? m_decoration->margins() : QMargins();
        const QSize frameSize = decorated ? m_decoration->frameSizeFor(committed) : committed;
        const QRect available = availableFrameRectAt(parentOf(window) ? parentOf(window)->clientRect().center() : m_pointerPosition);

        Window *parent = parentOf(window);
        if (parent && parent->isPlaced()) {
            if (window->shellSurface() && window->shellSurface()->isModal()) {
                const QRect parentFrame = parent->frameRect();
                int x = parentFrame.center().x() - frameSize.width() / 2;
                int y = parentFrame.center().y() - frameSize.height() / 2;

                x = qBound(available.left(), x, qMax(available.left(), available.right() - frameSize.width()));
                y = qBound(available.top(), y, qMax(available.top(), available.bottom() - frameSize.height()));

                window->setPosition(QPoint(x, y) + QPoint(margins.left(), margins.top()));
                window->markPlaced();
                continue;
            }

            if (!decorated && m_pointerPosition != QPoint()) {
                const QPoint origin = m_pointerPosition - QPoint(frameSize.width() / 2, qMin(frameSize.height() / 2, 16));
                window->setPosition(constrainFramePosition(window, origin));
                window->markPlaced();
                continue;
            }
        }

        const int cascade = static_cast<int>(m_placementIndex++ % kCascadeCount) * kCascadeStep;
        const int maximumX = qMax(kCascadeMargin, available.width() - frameSize.width() - kCascadeMargin);
        const int maximumY = qMax(kCascadeMargin, available.height() - frameSize.height() - kCascadeMargin);
        const QPoint frameTopLeft(available.left() + qMin(kCascadeMargin + cascade, maximumX),
                                  available.top() + qMin(kCascadeMargin + cascade, maximumY));
        window->setPosition(frameTopLeft + QPoint(margins.left(), margins.top()));
        window->markPlaced();
    }
}

void WindowManager::updatePopupPositions()
{
    for (SurfaceView *view : std::as_const(m_popups)) {
        QWaylandXdgPopup *popup = m_popupShells.value(view);
        if (!popup || !popup->parentXdgSurface())
            continue;

        const SurfaceView *parent = viewForXdgSurface(popup->parentXdgSurface());
        if (!parent)
            continue;

        const QRect previous = view->surfaceRect();
        view->setWindowPosition(parent->windowPosition() + popup->unconstrainedPosition());
        if (view->surfaceRect() != previous)
            m_damage |= QRegion(previous) | QRegion(view->surfaceRect());
    }
}

void WindowManager::ensureWindowReachable(Window *window)
{
    if (m_outputs.isEmpty() || !window->isPlaced() || window->isFullscreen() || window->isMaximized()
        || window == m_grabWindow)
        return;
    const QRect tab = window->isDecorated() ? window->tabRect() : window->clientRect();
    for (const auto &output : m_outputs) {
        const QRect visible = output.geometry & tab;
        if (visible.width() >= qMin(kMinimumVisible, tab.width()) && visible.height() > 0)
            return;
    }
    window->setPosition(constrainFramePosition(window, window->position()));
}

SurfaceView *WindowManager::viewForXdgSurface(QWaylandXdgSurface *xdgSurface) const
{
    if (!xdgSurface)
        return nullptr;

    for (Window *window : m_windows) {
        if (window->view()->surface() == xdgSurface->surface())
            return window->view();
    }
    for (auto it = m_popupShells.cbegin(); it != m_popupShells.cend(); ++it) {
        if (it.value() && it.value()->xdgSurface() == xdgSurface)
            return it.key();
    }
    return nullptr;
}

QPoint WindowManager::constrainFramePosition(Window *window, const QPoint &clientTopLeft) const
{
    const bool decorated = window ? window->isDecorated() : true;
    const QMargins margins = decorated ? m_decoration->margins() : QMargins();
    const QSize frameSize = decorated ? m_decoration->frameSizeFor(window->size()) : window->size();
    QPoint frameTopLeft = clientTopLeft - QPoint(margins.left(), margins.top());

    const QRect output = outputGeometryAt(m_interaction == Interaction::Move ? m_pointerPosition : clientTopLeft);
    const int maximumX = output.right() + 1 - kMinimumVisible;
    const int minimumX = output.left() + kMinimumVisible - frameSize.width();
    frameTopLeft.setX(qBound(qMin(minimumX, maximumX), frameTopLeft.x(), maximumX));
    frameTopLeft.setY(qBound(output.top(), frameTopLeft.y(), qMax(output.top(), output.bottom() + 1 - kMinimumVisible)));

    return frameTopLeft + QPoint(margins.left(), margins.top());
}

} // namespace bqs::wm
