#include "compositor/Compositor.hpp"

#include "compositor/SurfaceView.hpp"
#include "renderer/Gl13Renderer.hpp"
#include "shell/Shell.hpp"
#include "shell/ShellWidget.hpp"
#include "wm/Window.hpp"
#include "wm/WindowManager.hpp"

#include <QDebug>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QRegion>
#include <QWaylandOutput>
#include <QWaylandSeat>
#include <QWaylandSurface>
#include <QWaylandXdgDecorationManagerV1>
#include <QWaylandXdgShell>
#include <QWindow>

namespace bqs {

Compositor::Compositor(QObject *parent)
    : QWaylandCompositor(parent), m_decoration(std::make_unique<deco::Decoration>(QGuiApplication::font()))
{
    setUseHardwareIntegrationExtension(false);

    m_windowManager = new wm::WindowManager(m_decoration.get(), this);
    connect(m_windowManager, &wm::WindowManager::damaged, this, &Compositor::renderRequested);
    connect(m_windowManager, &wm::WindowManager::keyboardFocusRequested, this, [this](SurfaceView *view) {
        defaultSeat()->setKeyboardFocus(view ? view->surface() : nullptr);
    });
}

Compositor::~Compositor() = default;

void Compositor::setWindow(QWindow *window)
{
    Q_ASSERT(!m_initialized);
    m_window = window;
}

void Compositor::initialize()
{
    if (m_initialized)
        return;
    if (!m_window)
        qFatal("Cannot initialize B.QS without an output window");

    m_output = new QWaylandOutput(this, m_window);
    m_output->setManufacturer(QStringLiteral("B.QS"));
    m_output->setModel(QStringLiteral("Nested development output"));
    m_output->setScaleFactor(qMax(1, qRound(m_window->devicePixelRatio())));
    m_output->setSizeFollowsWindow(true);

    QWaylandCompositor::create();

    m_xdgShell = new QWaylandXdgShell(this);
    connect(m_xdgShell, &QWaylandXdgShell::toplevelCreated, this, &Compositor::handleToplevelCreated);
    connect(m_xdgShell, &QWaylandXdgShell::popupCreated, this, &Compositor::handlePopupCreated);

    // B.QS draws every window frame itself, so clients are asked not to.
    m_xdgDecoration = new QWaylandXdgDecorationManagerV1;
    m_xdgDecoration->setExtensionContainer(this);
    m_xdgDecoration->setPreferredMode(QWaylandXdgToplevel::ServerSideDecoration);
    m_xdgDecoration->initialize();

    m_shell = new shell::Shell(m_windowManager, socketName(), this);
    connect(m_shell, &shell::Shell::damaged, this, &Compositor::renderRequested);
    connect(m_shell, &shell::Shell::quitRequested, this, &Compositor::quitRequested);

    m_initialized = true;
    qInfo().noquote() << "B.QS Wayland socket:" << socketName();
}

void Compositor::render(Gl13Renderer *renderer, const QSize &logicalSize, qreal devicePixelRatio)
{
    m_windowManager->setOutputSize(logicalSize);
    m_shell->setOutputSize(logicalSize);
    m_windowManager->updateForFrame();

    if (m_output)
        m_output->frameStarted();

    renderer->beginFrame(logicalSize, devicePixelRatio, m_shell->desktopColor());

    // Latch every client's newest buffer before drawing anything, so that a
    // surface which is not composited this frame still releases its buffers.
    const QList<wm::Window *> &windows = m_windowManager->windows();
    for (wm::Window *window : windows)
        renderer->syncSurface(window->view());
    for (SurfaceView *popup : m_windowManager->popups())
        renderer->syncSurface(popup);

    for (wm::Window *window : windows) {
        SurfaceView *view = window->view();
        if (!view->hasContent())
            continue;

        const QRect clientRect = window->clientRect();
        for (const deco::ColoredRect &border : m_decoration->borderRects(clientRect))
            renderer->drawSolidRect(border.rect, border.color);
        renderer->drawImage(window, window->tabImage(devicePixelRatio), window->tabRevision(), window->tabRect());

        // While a drag resizes the frame ahead of the client, the part of the
        // new client area the old buffer does not reach shows the frame colour.
        const QRect presentation = window->presentationRect();
        if (presentation != clientRect) {
            for (const QRect &gap : QRegion(clientRect).subtracted(QRegion(presentation)))
                renderer->drawSolidRect(gap, deco::Decoration::baseColor());
        }

        renderer->setClip(clientRect);
        renderer->drawSurface(view, QRect(window->surfaceOrigin(), view->surface()->destinationSize()));
        renderer->clearClip();
    }

    for (SurfaceView *popup : m_windowManager->popups()) {
        if (popup->hasContent())
            renderer->drawSurface(popup, popup->surfaceRect());
    }

    // The shell is composited above every window, the way the Deskbar is always
    // reachable in BeOS.
    for (const shell::Shell::Layer &layer : m_shell->layers()) {
        renderer->drawImage(layer.widget, layer.widget->backingImage(devicePixelRatio),
                            layer.widget->revision(), layer.geometry);
    }

    renderer->endFrame();

    if (m_output)
        m_output->sendFrameCallbacks();
}

void Compositor::handleMousePress(const QPoint &position, Qt::MouseButton button)
{
    if (m_shell->handlePointerPress(position, button)) {
        m_pointerConsumed = true;
        m_pointerGrab = nullptr;
        defaultSeat()->setMouseFocus(nullptr);
        return;
    }

    if (m_windowManager->hitTest(position).region == deco::Region::None) {
        m_shell->handleDesktopPress(position, button);
        m_pointerConsumed = true;
        m_pointerGrab = nullptr;
        defaultSeat()->setMouseFocus(nullptr);
        return;
    }

    if (m_windowManager->pointerPress(position, button)) {
        m_pointerConsumed = true;
        m_pointerGrab = nullptr;
        defaultSeat()->setMouseFocus(nullptr);
        return;
    }

    if (!m_pointerGrab)
        m_pointerGrab = m_windowManager->hitTest(position).view;

    forwardPointerMove(position);
    defaultSeat()->sendMousePressEvent(button);
}

void Compositor::handleMouseRelease(const QPoint &position, Qt::MouseButton button, Qt::MouseButtons buttons)
{
    const bool handledByShell = m_shell->handlePointerRelease(position, button);
    const bool handledByWindowManager = !handledByShell && m_windowManager->pointerRelease(position, button);
    if (m_pointerConsumed || handledByShell || handledByWindowManager) {
        if (buttons == Qt::NoButton)
            m_pointerConsumed = false;
        return;
    }

    forwardPointerMove(position);
    defaultSeat()->sendMouseReleaseEvent(button);

    if (buttons != Qt::NoButton)
        return;

    m_pointerGrab = nullptr;
    forwardPointerMove(position);
}

void Compositor::handleMouseMove(const QPoint &position)
{
    if (m_windowManager->pointerMove(position))
        return;
    if (m_shell->handlePointerMove(position) || m_pointerConsumed)
        return;

    forwardPointerMove(position);
}

void Compositor::handleMouseWheel(const QPoint &angleDelta)
{
    if (m_windowManager->isInteracting() || m_pointerConsumed)
        return;

    if (angleDelta.x() != 0)
        defaultSeat()->sendMouseWheelEvent(Qt::Horizontal, angleDelta.x());
    if (angleDelta.y() != 0)
        defaultSeat()->sendMouseWheelEvent(Qt::Vertical, angleDelta.y());
}

void Compositor::handleKeyPress(QKeyEvent *event)
{
    if (m_shell->handleKeyPress(event))
        return;

    defaultSeat()->sendKeyPressEvent(event->nativeScanCode());
}

void Compositor::handleKeyRelease(QKeyEvent *event)
{
    defaultSeat()->sendKeyReleaseEvent(event->nativeScanCode());
}

void Compositor::clearPointerFocus()
{
    if (!m_pointerGrab && !m_windowManager->isInteracting())
        defaultSeat()->setMouseFocus(nullptr);
}

Qt::CursorShape Compositor::cursorShape(const QPoint &position) const
{
    if (!m_windowManager->isInteracting() && m_shell->coversPoint(position))
        return Qt::ArrowCursor;

    return m_windowManager->cursorShape(position);
}

QWaylandSeat *Compositor::createSeat()
{
    return new QWaylandSeat(this, QWaylandSeat::Pointer | QWaylandSeat::Keyboard);
}

void Compositor::handleToplevelCreated(QWaylandXdgToplevel *toplevel, QWaylandXdgSurface *xdgSurface)
{
    Q_UNUSED(xdgSurface);

    wm::Window *window = m_windowManager->addToplevel(toplevel);
    window->view()->setOutput(m_output);
    connect(window->view(), &QWaylandView::surfaceDestroyed, this,
            [this, window] { m_windowManager->removeWindow(window); });
    emit renderRequested();
}

void Compositor::handlePopupCreated(QWaylandXdgPopup *popup, QWaylandXdgSurface *xdgSurface)
{
    Q_UNUSED(xdgSurface);

    SurfaceView *view = m_windowManager->addPopup(popup);
    view->setOutput(m_output);
    connect(view, &QWaylandView::surfaceDestroyed, this, [this, view] { m_windowManager->removePopup(view); });
    emit renderRequested();
}

void Compositor::forwardPointerMove(const QPoint &position)
{
    SurfaceView *view = m_pointerGrab ? m_pointerGrab.data() : m_windowManager->hitTest(position).view;
    defaultSeat()->sendMouseMoveEvent(view, view ? view->mapToSurface(position) : position, position);
}

} // namespace bqs
