#include "compositor/Compositor.hpp"

#include "compositor/DmabufClientBuffer.hpp"
#include "compositor/XWaylandManager.hpp"
#include "compositor/XdgShellSurface.hpp"
#include "compositor/XdgToplevelDrag.hpp"
#include "compositor/LinuxDmabuf.hpp"
#include "compositor/PointerConstraints.hpp"
#include "compositor/SurfaceView.hpp"
#include "platform/BufferAge.hpp"
#include "platform/XWaylandServer.hpp"
#include "renderer/Gl13Renderer.hpp"
#include "shell/Shell.hpp"
#include "shell/ShellWidget.hpp"
#include "wm/Window.hpp"
#include "wm/WindowManager.hpp"

#include <QDebug>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QRegion>
#include <QWaylandDrag>
#include <QWaylandOutput>
#include <QWaylandOutputMode>
#include <QWaylandSeat>
#include <QWaylandXdgToplevel>

#include <QtWaylandCompositor/private/qwaylandkeyboard_p.h>
#include <QtWaylandCompositor/private/qwaylandxdgoutputv1_p.h>

#include <drm_fourcc.h>
#include <QWaylandSurface>
#include <QWaylandViewporter>
#include <QWaylandXdgDecorationManagerV1>
#include <QWaylandXdgOutputV1>
#include <QWaylandXdgShell>
#include <QWaylandXdgSurface>
#include <QWindow>

#include <wayland-server-core.h>

namespace bqs {

namespace {

/*
 * The X in a DRM FourCC is the whole point: XRGB8888 has the same bytes as
 * ARGB8888 and no alpha channel, so a buffer in such a format is opaque
 * whatever those bits hold.  Only formats B.QS actually offers are listed; an
 * unknown one answers "not proved", which is the safe way round.
 */
bool formatIsOpaque(quint32 fourcc)
{
    switch (fourcc) {
    case DRM_FORMAT_XRGB8888:
    case DRM_FORMAT_XBGR8888:
    case DRM_FORMAT_RGBX8888:
    case DRM_FORMAT_BGRX8888:
    case DRM_FORMAT_XRGB2101010:
    case DRM_FORMAT_XBGR2101010:
    case DRM_FORMAT_RGB565:
    case DRM_FORMAT_BGR565:
    case DRM_FORMAT_RGB888:
    case DRM_FORMAT_BGR888:
        return true;
    default:
        return false;
    }
}

/*
 * Is every pixel this view presents opaque?
 *
 * An ACCELERATED client's buffer is the one whose opacity is worth proving: a
 * fullscreen game's frame is opaque, and proving it is what lets this frame
 * skip the desktop, every other window and the shell.  SurfaceView cannot
 * answer for such a buffer, so the answer lives here, where the dma-buf
 * description B.QS kept when it created the buffer is in reach.
 */
bool viewIsOpaque(SurfaceView *view)
{
    if (!view || !view->hasContent())
        return false;
    // The client's own declaration covers every buffer type.
    if (view->declaredOpaque())
        return true;

    const QWaylandBufferRef buffer = view->currentBuffer();
    if (buffer.hasContent() && !buffer.isSharedMemory()) {
        struct ::wl_resource *resource = const_cast<QWaylandBufferRef &>(buffer).wl_buffer();
        const platform::DmabufDescription *description = LinuxDmabuf::descriptionFor(resource);

        return description && formatIsOpaque(description->format);
    }
    return view->isOpaque();
}

} // namespace

namespace {

/*!
 * Damage is remembered this far back.
 *
 * A frame whose buffer is older than this repaints the whole output, so the
 * history only has to be deep enough that a normal swap chain does not keep
 * falling off the end of it.
 */
constexpr int kDamageHistoryDepth = 8;
//! Past this many rectangles a repaint region is cheaper as its bounding box.
constexpr int kMaximumRepaintRects = 8;
/*!
 * How many frames a full repaint covers.
 *
 * One full frame only initialises one buffer of the swap chain; the others are
 * still undefined and would show through wherever the next frames report no
 * damage. Repainting the whole output for as many frames as the longest
 * plausible chain - Mesa's DRI3 uses at most four buffers - gives every buffer
 * a known starting point, after which the buffer age is enough.
 */
constexpr int kFullRepaintFrames = 4;

} // namespace

Compositor::Compositor(QObject *parent)
    : QWaylandCompositor(parent), m_decoration(std::make_unique<deco::Decoration>(QGuiApplication::font()))
{
    // Accelerated clients are welcome: the extension tells a Qt client which
    // client buffer integration this compositor speaks. Clients that go through
    // Mesa's own wayland-egl find the same path without it.
    setUseHardwareIntegrationExtension(true);
    m_forceFullRepaint = qEnvironmentVariableIsSet("BQS_FULL_REPAINT");
    m_debugDamage = qEnvironmentVariableIsSet("BQS_DAMAGE_DEBUG");
    m_fullRepaintFrames = kFullRepaintFrames;

    m_windowManager = new wm::WindowManager(m_decoration.get(), this);
    m_windowManager->setOutputModeRequester(
            [this](const QSize &size) { return requestOutputMode(size); });
    connect(m_windowManager, &wm::WindowManager::damaged, this, &Compositor::renderRequested);
    connect(m_windowManager, &wm::WindowManager::keyboardFocusRequested, this, [this](SurfaceView *view) {
        defaultSeat()->setKeyboardFocus(view ? view->surface() : nullptr);
    });
}

Compositor::~Compositor()
{
    if (m_protocolLogger)
        wl_protocol_logger_destroy(m_protocolLogger);
}

void Compositor::setWindow(QWindow *window)
{
    Q_ASSERT(!m_initialized);
    m_window = window;
}

void Compositor::setOutputSize(const QSize &size, int refreshRate)
{
    Q_ASSERT(!m_initialized);
    m_configuredOutputSize = size;
    m_configuredRefreshRate = refreshRate;
}

void Compositor::setOutputModeSetter(std::function<QWaylandOutputMode(const QSize &)> setter)
{
    m_outputModeSetter = std::move(setter);
}

void Compositor::setDirectPresenter(
        std::function<DirectPresentationResult(const platform::DmabufDescription &)> presenter)
{
    m_directPresenter = std::move(presenter);
}

void Compositor::setDirectPresentationRevoker(
        std::function<void(const platform::DmabufDescription *)> revoker)
{
    m_directPresentationRevoker = std::move(revoker);
}

bool Compositor::requestOutputMode(const QSize &size)
{
    if (!m_outputModeSetter || !m_output)
        return false;

    const QWaylandOutputMode mode = m_outputModeSetter(size);
    if (!mode.isValid())
        return false;
    const QSize achieved = mode.size();
    if (mode == m_output->currentMode())
        return true;

    /*
     * Republish the output at the new mode.  A client reads its size from
     * wl_output, and the window manager and the shell lay out against it, so
     * changing the CRTC without saying so leaves every one of them describing
     * a screen that no longer exists.
     */
    /*
     * Both Qt setters send wl_output.done. Queue the new logical size before
     * setCurrentMode() publishes its done, so clients never observe a small
     * physical mode paired with the old desktop logical size. SDL computes a
     * scale from that pair. The public setter below then updates Qt's cached
     * geometry and completes the xdg-output event batch for older clients.
     * The desktop remains the preferred mode; current describes the hardware.
     */
    if (m_xdgOutput && m_xdgOutput->logicalSize() != achieved)
        QWaylandXdgOutputV1Private::get(m_xdgOutput)->sendLogicalSize(achieved);
    m_output->addMode(mode);
    m_output->setCurrentMode(mode);
    /*
     * And say so through xdg-output in the same breath: toolkits read the
     * logical size from there, and leaving it to the next frame is a window in
     * which a client can size itself to the mode that just went away.
     */
    if (m_xdgOutput && m_xdgOutput->logicalSize() != achieved)
        m_xdgOutput->setLogicalSize(achieved);

    m_windowManager->setOutputSize(achieved);
    m_shell->setOutputSize(achieved);
    requestFullRepaint();
    return true;
}

void Compositor::initialize()
{
    if (m_initialized)
        return;
    if (!m_window && m_configuredOutputSize.isEmpty())
        qFatal("Cannot initialize B.QS without an output");

    m_output = new QWaylandOutput(this, m_window);
    m_output->setManufacturer(QStringLiteral("B.QS"));
    // One compositor pixel per output pixel, always: a host's scale factor is
    // the host's business and a real mode has no scale factor at all.
    m_output->setScaleFactor(1);
    if (m_window) {
        m_output->setModel(QStringLiteral("Nested development output"));
        m_output->setSizeFollowsWindow(true);
    } else {
        m_output->setModel(QStringLiteral("DRM/KMS output"));
        const QWaylandOutputMode mode(m_configuredOutputSize, m_configuredRefreshRate);
        m_output->addMode(mode, true);
        m_output->setCurrentMode(mode);
    }

    // Qt looks up the client buffer integration by this key while it creates
    // the display, and B.QS registers itself as the plugin behind it.
    qputenv("QT_WAYLAND_CLIENT_BUFFER_INTEGRATION", "bqs-dmabuf");
    m_windowManager->setOutput(m_output);
    QWaylandCompositor::create();

    // Games need both globals: relative motion carries unclipped mouse deltas,
    // while pointer lock suppresses the ordinary absolute cursor motion.
    m_pointerConstraints = std::make_unique<PointerConstraints>(this);

    /*
     * QWaylandXdgPopupPrivate accepts xdg_popup.grab but its handler is still
     * unimplemented in Qt 6.10, and the public popup API does not expose the
     * request. Observe it at the Wayland display so menus can retain their
     * grab semantics without treating ordinary non-grabbing tooltips as modal.
     */
    m_protocolLogger = wl_display_add_protocol_logger(
            display(),
            [](void *data, wl_protocol_logger_type direction, const wl_protocol_logger_message *message) {
                if (direction != WL_PROTOCOL_LOGGER_REQUEST || !message || !message->message
                    || std::strcmp(message->message->name, "grab") != 0
                    || std::strcmp(wl_resource_get_class(message->resource), "xdg_popup") != 0) {
                    return;
                }

                auto *compositor = static_cast<Compositor *>(data);
                compositor->m_windowManager->registerPopupGrab(wl_resource_get_client(message->resource));
            },
            this);

    m_xdgShell = new QWaylandXdgShell(this);
    connect(m_xdgShell, &QWaylandXdgShell::toplevelCreated, this, &Compositor::handleToplevelCreated);
    connect(m_xdgShell, &QWaylandXdgShell::popupCreated, this, &Compositor::handlePopupCreated);

    // B.QS draws every window frame itself, so clients are asked not to.
    m_xdgDecoration = new QWaylandXdgDecorationManagerV1;
    m_xdgDecoration->setExtensionContainer(this);
    m_xdgDecoration->setPreferredMode(QWaylandXdgToplevel::ServerSideDecoration);
    m_xdgDecoration->initialize();

    m_xdgToplevelDragManager = new XdgToplevelDragManager(this);
    m_xdgToplevelDragManager->initialize();
    connect(m_xdgToplevelDragManager, &XdgToplevelDragManager::toplevelAttached, this,
            [this](QWaylandXdgToplevel *toplevel, const QPoint &offset) {
                m_dragToplevel = toplevel;
                m_dragOffset = offset;
                if (toplevel && toplevel->xdgSurface() && toplevel->xdgSurface()->surface()) {
                    wm::Window *window = m_windowManager->windowForSurface(toplevel->xdgSurface()->surface());
                    if (window) {
                        window->setPosition(m_pointerPosition - offset);
                        window->markPlaced();
                        m_windowManager->raise(window);
                        emit renderRequested();
                    }
                }
            });
    connect(m_xdgToplevelDragManager, &XdgToplevelDragManager::dragEnded, this,
            [this] {
                m_dragToplevel = nullptr;
                emit renderRequested();
            });

    /*
     * Clients can render at their chosen resolution while presenting at the
     * output size. Qt publishes the viewport as sourceGeometry/destinationSize,
     * which the renderer and input mapping already consume.
     */
    new QWaylandViewporter(this);
    auto *xdgOutputManager = new QWaylandXdgOutputManagerV1(this);
    m_xdgOutput = new QWaylandXdgOutputV1(m_output, xdgOutputManager);
    /*
     * QWaylandXdgOutputV1 has an independent logical size whose default is
     * -1x-1.  Qt clients use it to constrain popup windows and collapse QMenus
     * to 0x0 when it is invalid.
     */
    const QSize initialOutputSize = m_window ? m_window->size() * m_window->devicePixelRatio()
                                             : m_configuredOutputSize;
    m_xdgOutput->setLogicalSize(initialOutputSize);
    m_xdgOutput->setName(QStringLiteral("BQS-1"));
    m_xdgOutput->setDescription(QStringLiteral("B.QS output"));

    enableAcceleratedClients();

    m_shell = new shell::Shell(m_windowManager, socketName(), this);
    connect(m_shell, &shell::Shell::damaged, this, &Compositor::renderRequested);
    connect(m_shell, &shell::Shell::quitRequested, this, &Compositor::quitRequested);

    startXWayland();

    m_initialized = true;
    qInfo().noquote() << "B.QS Wayland socket:" << socketName();
}

void Compositor::render(Gl13Renderer *renderer, const QSize &logicalSize, qreal devicePixelRatio)
{
    if (m_xdgOutput->logicalSize() != logicalSize)
        m_xdgOutput->setLogicalSize(logicalSize);

    m_windowManager->setOutputSize(logicalSize);
    m_shell->setOutputSize(logicalSize);
    m_windowManager->updateForFrame();

    const QRect outputRect(QPoint(0, 0), logicalSize);
    QRegion damage = m_windowManager->takeDamage() | m_shell->takeDamage();
    if (logicalSize != m_lastOutputSize) {
        m_lastOutputSize = logicalSize;
        m_fullRepaintFrames = kFullRepaintFrames;
    }
    if (m_fullRepaintFrames > 0) {
        --m_fullRepaintFrames;
        damage = QRegion(outputRect);
        m_damageHistory.clear();
    }
    damage &= QRegion(outputRect);

    /*
     * The back buffer being drawn into still holds the frame from `age` swaps
     * ago, so this frame has to repaint its own damage plus the damage of the
     * age - 1 frames in between. Without a buffer age there is nothing to base
     * that on, and the whole output is repainted.
     */
    /*
     * The backend's bias covers a presentation path that rotates through more
     * buffers than EGL admits to; BQS_AGE_EXTRA adds to it for measuring.
     */
    int age = m_forceFullRepaint ? 0 : platform::queryBufferAge();
    if (age > 0)
        age += m_bufferAgeBias + qEnvironmentVariableIntValue("BQS_AGE_EXTRA");
    if (++m_frameCount > 2)
        renderer->noteBufferAge(age);
    QRegion repaint = damage;
    if (age <= 0 || age - 1 > m_damageHistory.size()) {
        /*
         * Either the age is unknown, or the buffer is older than anything
         * remembered about it. Stopping at the end of the history instead would
         * leave whatever is older than that unpainted, which shows as stale
         * fragments and as flicker when the age varies from frame to frame -
         * the XVR-1200 reports 2 and 4 in consecutive frames.
         */
        repaint = QRegion(outputRect);
    } else {
        for (int index = 0; index < age - 1; ++index)
            repaint |= m_damageHistory.at(index);
    }

    m_damageHistory.prepend(damage);
    while (m_damageHistory.size() > kDamageHistoryDepth)
        m_damageHistory.removeLast();

    if (repaint.rectCount() > kMaximumRepaintRects)
        repaint = QRegion(repaint.boundingRect());

    if (m_debugDamage) {
        qInfo().noquote() << "B.QS frame" << m_frameCount + 1 << "age" << age << "damage"
                          << damage.boundingRect() << damage.rectCount() << "rects, repaint"
                          << repaint.boundingRect() << repaint.rectCount() << "rects";
    }

    if (m_output)
        m_output->frameStarted();

    // Latch every client's newest buffer before drawing anything, so that a
    // surface which is not composited this frame still releases its buffers.
    const QList<wm::Window *> &windows = m_windowManager->windows();
    for (wm::Window *window : windows)
        renderer->syncSurface(window->view());
    for (SurfaceView *popup : m_windowManager->popups())
        renderer->syncSurface(popup);

    /*
     * Occlusion, walked from the front: a window whose whole decoration and
     * client area is already covered by opaque pixels above it is not drawn at
     * all. Only what B.QS can prove is opaque counts - its own frame, and a
     * client buffer without an alpha channel.
     */
    const QList<shell::Shell::Layer> layers = m_shell->layers();

    /*
     * A FULLSCREEN CLIENT GETS THE GLASS TO ITSELF.
     *
     * When the front window is fullscreen, opaque and covers the output, every
     * other thing this function would draw is invisible: the desktop, the
     * windows behind it, its own decoration, and the shell -- the Deskbar
     * included, which is otherwise composited above everything the way it is
     * always reachable in BeOS.  Drawing them costs CPU in this process and
     * fill rate the game is competing for, and none of it reaches the screen.
     *
     * The proof has to be about pixels, not about the state flag: `opaque`
     * means a buffer with no alpha channel, and the window covers the output.
     * A surface smaller than the output -- a mode with another aspect ratio, or
     * the frame between the configure and the client catching up -- is centred
     * and the rest is filled black, which xdg_toplevel.set_fullscreen asks for;
     * that is known pixels too.  Taking the ordinary path for it instead showed
     * the frame at the top left with the desktop and the Deskbar around it.
     */
    wm::Window *exclusive = nullptr;
    for (auto it = windows.crbegin(); it != windows.crend(); ++it) {
        wm::Window *window = *it;
        if (!window->view()->hasContent())
            continue;
        if (window->isFullscreen() && viewIsOpaque(window->view())
            && window->clientRect().contains(outputRect)) {
            exclusive = window;
        } else if (window->isFullscreen() && !m_exclusiveRefused) {
            // A fullscreen window that does NOT get the output is the case
            // worth explaining: from outside it looks identical to one that
            // was never asked to go fullscreen at all.
            m_exclusiveRefused = true;
            qInfo() << "B.QS keeps compositing behind fullscreen" << window->title()
                    << "opaque" << viewIsOpaque(window->view())
                    << "client" << window->clientRect()
                    << "presented" << window->presentationRect()
                    << "output" << outputRect;
        }
        break;
    }

    // Exact, opaque, unscaled fullscreen only. A popup/crop/offset goes through
    // GL so it cannot disappear behind a successful whole-display copy.
    const bool noPopups = m_windowManager->popups().isEmpty();
    bool directExact = false;
    bool directAttempted = false;
    if (exclusive && m_directPresenter && devicePixelRatio == 1.0 && noPopups) {
        SurfaceView *view = exclusive->view();
        QWaylandSurface *surface = view->surface();
        QWaylandBufferRef buffer = view->currentBuffer();
        const platform::DmabufDescription *description =
                LinuxDmabuf::descriptionFor(buffer.wl_buffer());
        DirectPresentationResult direct = DirectPresentationResult::Failed;
        directExact = description && description->size == logicalSize
                && exclusive->clientRect() == outputRect
                && view->surfaceRect() == outputRect
                && surface->bufferScale() == 1
                && surface->contentOrientation() == Qt::PrimaryOrientation
                && surface->sourceGeometry() == QRectF(outputRect);
        if (directExact) {
            directAttempted = true;
            direct = m_directPresenter(*description);
        } else if (qEnvironmentVariableIntValue("BQS_DIRECT_TRACE") == 1) {
            static bool reported = false;
            if (!reported) {
                qInfo() << "B.QS direct candidate is not exact: dmabuf"
                        << (description != nullptr) << "buffer"
                        << (description ? description->size : QSize()) << "logical" << logicalSize
                        << "client" << exclusive->clientRect() << "surface" << view->surfaceRect()
                        << "scale" << surface->bufferScale() << "orientation"
                        << surface->contentOrientation() << "source" << surface->sourceGeometry()
                        << "output" << outputRect;
                reported = true;
            }
        }
        if (direct != DirectPresentationResult::Failed) {
            if (!m_directPresentationActive)
                qInfo() << "B.QS direct presentation for" << exclusive->title();
            m_directPresentationActive = true;
            m_directPresentationView = view;
            // Invalidate GL history without scheduling another frame. A
            // requestFullRepaint() here feeds renderRequested back into this
            // path forever, copying the producer's next, unfinished frame
            // between commits and making every DRAW compete with a swap.
            m_fullRepaintFrames = kFullRepaintFrames;
            m_damageHistory.clear();
            if (m_output && direct == DirectPresentationResult::Presented)
                m_output->sendFrameCallbacks();
            return;
        }
    }
    if (m_directPresentationActive) {
        if (qEnvironmentVariableIntValue("BQS_DIRECT_TRACE") == 1) {
            qInfo() << "B.QS direct eligibility lost: exclusive" << (exclusive != nullptr)
                    << "devicePixelRatio" << devicePixelRatio << "popups"
                    << m_windowManager->popups().size() << "exact" << directExact
                    << "backend attempted" << directAttempted;
        }
        const platform::DmabufDescription *description = nullptr;
        if (m_directPresentationView && m_directPresentationView->currentBuffer().hasContent()) {
            QWaylandBufferRef buffer = m_directPresentationView->currentBuffer();
            description = LinuxDmabuf::descriptionFor(buffer.wl_buffer());
        }
        if (m_directPresentationRevoker)
            m_directPresentationRevoker(description);
        qInfo() << "B.QS returns to GL composition";
        m_directPresentationActive = false;
        m_directPresentationView = nullptr;
        repaint = QRegion(outputRect);
        requestFullRepaint();
    }

    QRegion covered;
    if (!exclusive) {
        for (const shell::Shell::Layer &layer : layers) {
            if (layer.opaque)
                covered |= QRegion(layer.geometry);
        }
    }

    QList<wm::Window *> visible;
    for (auto it = windows.crbegin(); it != windows.crend(); ++it) {
        wm::Window *window = *it;
        if (!window->view()->hasContent())
            continue;

        const QRegion painted = window->isDecorated()
                ? (QRegion(window->bodyRect()) | QRegion(window->tabRect()))
                : QRegion(window->clientRect());
        if ((painted - covered).isEmpty())
            continue;

        visible.prepend(window);

        QRegion opaque;
        if (window->isDecorated()) {
            opaque = (QRegion(window->bodyRect()) - QRegion(window->clientRect()))
                    | QRegion(window->tabRect());
        }
        if (viewIsOpaque(window->view()))
            opaque |= QRegion(window->clientRect() & window->presentationRect());
        covered |= opaque;
    }

    renderer->beginFrame(logicalSize, devicePixelRatio, m_shell->desktopColor(), repaint,
                         exclusive == nullptr);

    if (exclusive) {
        // Said once, because the difference between "fullscreen" and "the
        // compositor actually stopped drawing everything else" is invisible
        // from outside and was worth a whole debugging session to establish.
        if (!m_exclusiveAnnounced) {
            m_exclusiveAnnounced = true;
            qInfo() << "B.QS gives the output to" << exclusive->title()
                    << "- desktop, other windows and shell are not drawn";
        }
        renderer->setClip(exclusive->clientRect());
        ColoredRectList border;
        for (const QRect &rect : QRegion(exclusive->clientRect()) - QRegion(exclusive->presentationRect()))
            border.append({ rect, Qt::black });
        renderer->drawSolidRects(border);
        renderer->drawSurface(exclusive->view(),
                              QRect(exclusive->surfaceOrigin(),
                                    exclusive->view()->surface()->destinationSize()),
                              exclusive->view()->surface()->sourceGeometry());
        renderer->clearClip();
        // A popup belongs to the window that opened it and is drawn above it --
        // a game's own menu must not vanish because the game went fullscreen.
        // The shell and everything behind still do not run.
        for (SurfaceView *popup : m_windowManager->popups()) {
            if (popup->hasContent())
                renderer->drawSurface(popup, popup->surfaceRect(), popup->surface()->sourceGeometry());
        }
        renderer->endFrame();
        if (m_output)
            m_output->sendFrameCallbacks();
        return;
    }

    for (wm::Window *window : std::as_const(visible)) {
        SurfaceView *view = window->view();
        const QRect clientRect = window->clientRect();
        if (window->isDecorated()) {
            renderer->drawSolidRects(m_decoration->borderRects(clientRect));
            // tabImage() can regenerate the image and advance its revision. Keep
            // that order explicit: function argument evaluation order must not let
            // the renderer see new pixels with the previous cache revision.
            const QImage &tabImage = window->tabImage(devicePixelRatio);
            const quint64 tabRevision = window->tabRevision();
            renderer->drawImage(window, tabImage, tabRevision, window->tabRect());
        }

        // While a drag resizes the frame ahead of the client, the part of the
        // new client area the old buffer does not reach shows the frame colour.
        // A fullscreen one is centred on a black fill instead.
        const QRect presentation = window->presentationRect();
        if (presentation != clientRect) {
            const QColor fill = window->isFullscreen() ? QColor(Qt::black) : deco::Decoration::baseColor();
            for (const QRect &gap : QRegion(clientRect).subtracted(QRegion(presentation)))
                renderer->drawSolidRect(gap, fill);
        }

        renderer->setClip(clientRect);
        renderer->drawSurface(view, QRect(window->surfaceOrigin(), view->surface()->destinationSize()),
                              view->surface()->sourceGeometry());
        renderer->clearClip();
    }

    for (SurfaceView *popup : m_windowManager->popups()) {
        if (popup->hasContent())
            renderer->drawSurface(popup, popup->surfaceRect(), popup->surface()->sourceGeometry());
    }

    // The shell is composited above every window, the way the Deskbar is always
    // reachable in BeOS.
    for (const shell::Shell::Layer &layer : layers) {
        const QImage &backingImage = layer.widget->backingImage(devicePixelRatio);
        const quint64 revision = layer.widget->revision();
        renderer->drawImage(layer.widget, backingImage, revision, layer.geometry,
                            layer.widget->revisionDamage());
    }

    renderer->endFrame();

    if (m_output)
        m_output->sendFrameCallbacks();
}

void Compositor::requestFullRepaint()
{
    m_fullRepaintFrames = kFullRepaintFrames;
    emit renderRequested();
}

void Compositor::setFullRepaint(bool enabled)
{
    Q_ASSERT(!m_initialized);
    m_forceFullRepaint = enabled || qEnvironmentVariableIsSet("BQS_FULL_REPAINT");
}

void Compositor::handleMousePress(const QPoint &position, Qt::MouseButton button)
{
    m_pointerPosition = position;
    if (m_windowManager->dismissPopupGrabAt(position, m_shell->coversPoint(position))) {
        m_pointerConsumed = true;
        m_pointerGrab = nullptr;
        defaultSeat()->setMouseFocus(nullptr);
        return;
    }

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
    m_pointerPosition = position;

    if (m_dragToplevel) {
        QWaylandDrag *drag = defaultSeat() ? defaultSeat()->drag() : nullptr;
        if (drag) {
            SurfaceView *view = m_windowManager->hitTest(position).view;
            QWaylandSurface *targetSurface = view ? view->surface() : nullptr;
            QWaylandSurface *dragSurface = (m_dragToplevel && m_dragToplevel->xdgSurface())
                    ? m_dragToplevel->xdgSurface()->surface() : nullptr;
            if (targetSurface && targetSurface != dragSurface) {
                QPoint surfacePos = view->mapToSurface(position);
                drag->dragMove(targetSurface, surfacePos);
                drag->drop();
            } else {
                if (m_xdgToplevelDragManager && m_xdgToplevelDragManager->activeDrag())
                    m_xdgToplevelDragManager->activeDrag()->completeDropOnDesktop();
                drag->cancelDrag();
            }
        }
        m_dragToplevel = nullptr;
        m_pointerGrab = nullptr;
        emit renderRequested();
        return;
    }

    // A decoration drag keeps the pointer grab even when its last position is
    // over the Deskbar or a menu. End it before the shell can consume release.
    const bool handledByWindowManager = m_windowManager->isInteracting()
            && m_windowManager->pointerRelease(position, button);
    const bool handledByShell = !handledByWindowManager && m_shell->handlePointerRelease(position, button);
    if (m_pointerConsumed || handledByShell || handledByWindowManager) {
        // A client-side title bar already received the press before requesting
        // xdg_toplevel.move/resize. Complete that press when the WM ends the
        // interaction; otherwise Qt's seat and our pointer grab keep routing
        // subsequent input to this old surface.
        if (handledByWindowManager && m_pointerGrab)
            defaultSeat()->sendMouseReleaseEvent(button);
        if (buttons == Qt::NoButton) {
            m_pointerConsumed = false;
            m_pointerGrab = nullptr;
            forwardPointerMove(position);
        }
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
    m_pointerPosition = position;

    QWaylandSurface *dragSurface = (m_dragToplevel && m_dragToplevel->xdgSurface())
            ? m_dragToplevel->xdgSurface()->surface() : nullptr;
    if (dragSurface) {
        wm::Window *window = m_windowManager->windowForSurface(dragSurface);
        if (window) {
            window->setPosition(position - m_dragOffset);
            window->markPlaced();
            emit renderRequested();
        }

        QWaylandDrag *drag = defaultSeat() ? defaultSeat()->drag() : nullptr;
        if (drag) {
            SurfaceView *view = m_windowManager->hitTest(position).view;
            QWaylandSurface *targetSurface = view ? view->surface() : nullptr;
            if (targetSurface && targetSurface != dragSurface) {
                QPoint surfacePos = view->mapToSurface(position);
                drag->dragMove(targetSurface, surfacePos);
            } else {
                drag->dragMove(nullptr, {});
            }
        }
        return;
    }

    if (m_windowManager->pointerMove(position))
        return;
    if (m_shell->handlePointerMove(position) || m_pointerConsumed)
        return;

    forwardPointerMove(position);
}

bool Compositor::handleRelativeMouseMove(const QPointF &delta, const QPointF &unaccelerated,
                                         quint64 timeUsec)
{
    if (!m_pointerConstraints || !defaultSeat() || !defaultSeat()->mouseFocus())
        return false;

    QWaylandSurface *surface = defaultSeat()->mouseFocus()->surface();
    return surface
            && m_pointerConstraints->sendRelativeMotion(surface, delta, unaccelerated, timeUsec);
}

void Compositor::handleMouseWheel(const QPoint &angleDelta)
{
    if (m_windowManager->isInteracting() || m_pointerConsumed)
        return;

    if (m_shell->handleMouseWheel(angleDelta))
        return;

    if (angleDelta.x() != 0)
        defaultSeat()->sendMouseWheelEvent(Qt::Horizontal, angleDelta.x());
    if (angleDelta.y() != 0)
        defaultSeat()->sendMouseWheelEvent(Qt::Vertical, angleDelta.y());
}

void Compositor::setBufferAgeBias(int bias)
{
    m_bufferAgeBias = qMax(0, bias);
}

void Compositor::setOwnsInput(bool ownsInput)
{
    m_ownsInput = ownsInput;
}

/*!
 * Do the keyboard bookkeeping Qt does for platform-delivered keys.
 *
 * QtWayland's WindowSystemEventHandler (qwaylandcompositor.cpp) runs this for
 * every key the platform plugin reports: it keeps the list of held keys that a
 * surface is given when it takes focus, rebuilds the keymap when it has
 * changed, and feeds the key to xkb so that wl_keyboard.modifiers goes out.
 * None of it happens for a key B.QS read from an evdev device itself.
 */
void Compositor::updateKeyboardState(QKeyEvent *event, bool pressed)
{
    QWaylandKeyboard *keyboard = defaultSeat() ? defaultSeat()->keyboard() : nullptr;
    if (!m_ownsInput || !keyboard || event->isAutoRepeat())
        return;

    const uint32_t state =
        pressed ? uint32_t(WL_KEYBOARD_KEY_STATE_PRESSED) : uint32_t(WL_KEYBOARD_KEY_STATE_RELEASED);
    QWaylandKeyboardPrivate *state_ = QWaylandKeyboardPrivate::get(keyboard);
    state_->keyEvent(event->nativeScanCode(), state);
    state_->maybeUpdateKeymap();
    state_->updateModifierState(event->nativeScanCode(), state);
}

void Compositor::handleKeyPress(QKeyEvent *event)
{
    updateKeyboardState(event, true);
    if (m_shell->handleKeyPress(event))
        return;

    defaultSeat()->sendKeyPressEvent(event->nativeScanCode());
}

void Compositor::handleKeyRelease(QKeyEvent *event)
{
    updateKeyboardState(event, false);
    defaultSeat()->sendKeyReleaseEvent(event->nativeScanCode());
}

void Compositor::clearPointerFocus()
{
    if (!m_pointerGrab && !m_windowManager->isInteracting())
        defaultSeat()->setMouseFocus(nullptr);
}

Qt::CursorShape Compositor::cursorShape(const QPoint &position) const
{
    if (!m_windowManager->isInteracting() && (m_shell->isPointerGrabbed() || m_shell->coversPoint(position)))
        return m_shell->cursorShape(position);

    // The client that has the pointer asked for no pointer; over its own
    // window, and while B.QS is not dragging its frame, that is its call.
    if (m_clientHidCursor && !m_windowManager->isInteracting()
        && m_windowManager->hitTest(position).view)
        return Qt::BlankCursor;

    return m_windowManager->cursorShape(position);
}

QWaylandSeat *Compositor::createSeat()
{
    QWaylandSeat *seat = new QWaylandSeat(this, QWaylandSeat::Pointer | QWaylandSeat::Keyboard);

    /*
     * A client owns the pointer's appearance while the pointer is over it, and
     * a null cursor surface is how it says "draw nothing".  Every fullscreen
     * game does that -- it has its own crosshair -- and B.QS was ignoring it,
     * so its own arrow sat on top of the game on the hardware cursor plane,
     * which no amount of not-compositing can remove.
     *
     * Only the hide is honoured.  Drawing the client's own cursor surface would
     * mean compositing a second surface, and the BeOS pointer is deliberately
     * B.QS's to draw everywhere else.
     */
    connect(seat, &QWaylandSeat::cursorSurfaceRequest, this,
            [this](QWaylandSurface *surface, int, int) {
                const bool hidden = surface == nullptr;

                if (m_clientHidCursor == hidden)
                    return;
                m_clientHidCursor = hidden;
                emit cursorShapeChanged();
            });
    return seat;
}

/*!
 * Make accelerated clients possible.
 *
 * The protocol side is ours - see compositor/LinuxDmabuf. Qt resolves an
 * attached wl_buffer through its own buffer manager, so the integration that
 * recognises those buffers reaches Qt as a static plugin; see
 * compositor/DmabufIntegrationPlugin.hpp.
 */
void Compositor::enableAcceleratedClients()
{
    m_linuxDmabuf = new LinuxDmabuf(this);
    m_linuxDmabuf->initialize();
}

/*!
 * Bring up XWayland, so legacy X11 applications have somewhere to connect.
 *
 * XWayland is a compatibility layer and nothing more: its windows are handed to
 * the same window manager as native ones, and its absence changes nothing about
 * how B.QS behaves.
 */
void Compositor::startXWayland()
{
    if (qEnvironmentVariableIsSet("BQS_NO_XWAYLAND"))
        return;

    m_xwaylandServer = new platform::XWaylandServer(this, this);
    connect(m_xwaylandServer, &platform::XWaylandServer::ready, this, [this] {
        m_xwaylandManager = new XWaylandManager(this, m_windowManager, m_xwaylandServer, this);
        if (!m_xwaylandManager->start()) {
            delete m_xwaylandManager;
            m_xwaylandManager = nullptr;
            return;
        }
        if (m_shell)
            m_shell->setX11Display(m_xwaylandServer->display());
    });

    if (!m_xwaylandServer->start()) {
        delete m_xwaylandServer;
        m_xwaylandServer = nullptr;
    }
}

void Compositor::handleToplevelCreated(QWaylandXdgToplevel *toplevel, QWaylandXdgSurface *xdgSurface)
{
    Q_UNUSED(xdgSurface);

    wm::Window *window = m_windowManager->addWindow(new XdgShellSurface(toplevel));
    if (m_dragToplevel && toplevel == m_dragToplevel) {
        window->setPosition(m_pointerPosition - m_dragOffset);
        window->markPlaced();
        m_windowManager->raise(window);
    }
    emit renderRequested();
}

void Compositor::handlePopupCreated(QWaylandXdgPopup *popup, QWaylandXdgSurface *xdgSurface)
{
    Q_UNUSED(xdgSurface);

    m_windowManager->addPopup(popup);
    emit renderRequested();
}

void Compositor::forwardPointerMove(const QPoint &position)
{
    SurfaceView *view = m_pointerGrab ? m_pointerGrab.data() : m_windowManager->hitTest(position).view;
    defaultSeat()->sendMouseMoveEvent(view, view ? view->mapToSurface(position) : position, position);
}

} // namespace bqs
