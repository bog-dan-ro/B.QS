#include "compositor/Compositor.hpp"
#include "compositor/DataDevice.hpp"
#include "compositor/Drag.hpp"
#include "compositor/FractionalScale.hpp"

#include "compositor/DmabufClientBuffer.hpp"
#include "compositor/XWaylandManager.hpp"
#include "compositor/XdgShellSurface.hpp"
#include "compositor/XdgToplevelDrag.hpp"
#include "compositor/LinuxDmabuf.hpp"
#include "compositor/PointerConstraints.hpp"
#include "compositor/PrimarySelection.hpp"
#include "compositor/SeatKeyboard.hpp"
#include "compositor/SurfaceView.hpp"
#include "compositor/Subsurface.hpp"
#include "platform/BufferAge.hpp"
#include "platform/XWaylandServer.hpp"
#include "renderer/Gl13Renderer.hpp"
#include "shell/Shell.hpp"
#include "shell/Desktop.hpp"
#include "shell/ShellWidget.hpp"
#include "wm/Window.hpp"
#include "wm/WindowManager.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFutureWatcher>
#include <QPainter>
#include <QStandardPaths>
#include <QtConcurrent>
#include <utility>
#include <algorithm>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QRegion>
#include <QWaylandOutput>
#include <QWaylandOutputMode>
#include <QWaylandSeat>
#include <QWaylandXdgToplevel>

#include <QtGui/private/qxkbcommon_p.h>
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
    : QWaylandCompositor(createSubsurfaceCompositorPrivate(this), parent), m_decoration(std::make_unique<deco::Decoration>(QGuiApplication::font()))
{
    // Accelerated clients are welcome: the extension tells a Qt client which
    // client buffer integration this compositor speaks. Clients that go through
    // Mesa's own wayland-egl find the same path without it.
    setUseHardwareIntegrationExtension(true);
    setAdditionalShmFormats({ShmFormat_ABGR8888});
    connect(this, &QWaylandCompositor::subsurfaceChanged, this, &Compositor::renderRequested);
    m_forceFullRepaint = qEnvironmentVariableIsSet("BQS_FULL_REPAINT");
    m_debugDamage = qEnvironmentVariableIsSet("BQS_DAMAGE_DEBUG");

    m_displayManager = new platform::DisplayManager(this);
    connect(m_displayManager, &platform::DisplayManager::changed, this, &Compositor::syncOutputs);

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
    // Before the data device, which a drag of an X11 client may still have a target of. The
    // server goes first: without its window manager it would reset itself, and abort at that.
    delete m_xwaylandServer;
    delete m_xwaylandManager;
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
    m_displayManager->updateMode(m_displayManager->configurations().first().id, mode);
    return true;
}

void Compositor::initialize()
{
    if (m_initialized)
        return;
    if (m_outputs.isEmpty() && !m_window && m_configuredOutputSize.isEmpty())
        qFatal("Cannot initialize B.QS without an output");

    if (m_outputs.isEmpty()) {
        const QSize size = m_window ? m_window->size() * m_window->devicePixelRatio() : m_configuredOutputSize;
        const QWaylandOutputMode mode(size, m_configuredRefreshRate);
        addOutput({{QStringLiteral("BQS-1"), mode, {}, 96, true, true},
                   tr("B.QS display"), {}, {mode}, bool(m_window)}, m_window);
    }
    for (auto it = m_outputs.begin(); it != m_outputs.end(); ++it) {
        it->output = new QWaylandOutput(this, it->window);
        it->output->setSizeFollowsWindow(false);
    }
    m_output = m_outputs.value(m_displayManager->configurations().first().id).output;

    // Qt looks up the client buffer integration by this key while it creates
    // the display, and B.QS registers itself as the plugin behind it.
    qputenv("QT_WAYLAND_CLIENT_BUFFER_INTEGRATION", "bqs-dmabuf");
    m_windowManager->setOutput(m_output);
    QWaylandCompositor::create();
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (m_ownsInput || state != Qt::ApplicationInactive)
            return;
        seatKeyboard()->queueModifierSync();
        // Qt resets the keys it tracks. A consumed modifier is tracked by B.QS
        // instead and may lose its release when the host takes focus.
        auto *keyboard = QWaylandKeyboardPrivate::get(defaultSeat()->keyboard());
        for (quint32 code : std::as_const(m_shellKeys)) {
            if (code)
                keyboard->updateModifierState(code, WL_KEYBOARD_KEY_STATE_RELEASED);
        }
        m_shellKeys.clear();
        m_windowManager->endWindowCycle();
    });

    // Games need both globals: relative motion carries unclipped mouse deltas,
    // while pointer lock suppresses the ordinary absolute cursor motion.
    m_pointerConstraints = std::make_unique<PointerConstraints>(this);

    m_dataDevice = std::make_unique<DataDevice>(this);
    connect(m_dataDevice.get(), &DataDevice::dragRequested, this, &Compositor::startDrag);
    m_primarySelection = std::make_unique<PrimarySelection>(this);

    /*
     * QWaylandXdgPopupPrivate accepts xdg_popup.grab but its handler is still
     * unimplemented in Qt 6.10, and the public popup API does not expose the
     * request. Observe it at the Wayland display so menus can retain their
     * grab semantics without treating ordinary non-grabbing tooltips as modal.
     */
    m_protocolLogger = wl_display_add_protocol_logger(
            display(),
            [](void *data, wl_protocol_logger_type direction, const wl_protocol_logger_message *message) {
                if (direction != WL_PROTOCOL_LOGGER_REQUEST || !message || !message->message)
                    return;

                const QByteArrayView name(message->message->name);
                const QByteArrayView interface(wl_resource_get_class(message->resource));
                if (interface == "xdg_popup" && name == "grab") {
                    auto *compositor = static_cast<Compositor *>(data);
                    compositor->m_windowManager->registerPopupGrab(wl_resource_get_client(message->resource));
                } else if (interface == "xdg_surface" && name == "set_window_geometry"
                           && message->arguments[2].i > 0 && message->arguments[3].i > 0) {
                    if (auto *xdg = QWaylandXdgSurface::fromResource(message->resource))
                        XdgShellSurface::handleWindowGeometryRequest(xdg, QRect(message->arguments[0].i,
                                message->arguments[1].i, message->arguments[2].i, message->arguments[3].i));
                }
            },
            this);

    m_xdgShell = new QWaylandXdgShell(this);
    // Now, not from its Polish event: this creates Qt's xdg-dialog global,
    // whose own Polish event must be queued before the flush below.
    m_xdgShell->initialize();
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
    m_fractionalScale = std::make_unique<FractionalScaleManager>(this, [this](QWaylandSurface *surface) {
        return surfaceScale(surface);
    });
    m_xdgOutputManager = new QWaylandXdgOutputManagerV1(this);

    enableAcceleratedClients();

    m_shell = new shell::Shell(m_windowManager, socketName(), this);
    connect(m_shell, &shell::Shell::damaged, this, &Compositor::renderRequested);
    connect(m_shell, &shell::Shell::quitRequested, this, &Compositor::quitRequested);

    /*
     * Run the extensions' deferred initialization now, while this compositor
     * exists. QWaylandCompositorExtension(container) records its container but
     * takes no QObject parent, and initializes from a Polish event it posts to
     * itself - Qt's QWaylandXdgShell makes such an extension of its own, the
     * xdg-dialog global, when it initializes. A compositor destroyed before
     * those events arrive leaves them queued, and they then append to its
     * freed extension list. One compositor per process never sees that; a
     * short test followed by another test crashed.
     */
    QCoreApplication::sendPostedEvents(nullptr, QEvent::Polish);

    m_initialized = true;
    m_shell->setDisplayManager(m_displayManager);
    syncOutputs();
    if (qEnvironmentVariableIsSet("BQS_OPEN_DISPLAY_SETTINGS"))
        m_shell->openDisplaySettings();
    startXWayland();
    qInfo().noquote() << "B.QS Wayland socket:" << socketName();
}

void Compositor::startSessionServices()
{
    if (m_shell)
        m_shell->startSessionServices();
}

void Compositor::addOutput(const platform::Display &display, QWindow *window)
{
    Q_ASSERT(!m_initialized);
    OutputState state;
    state.window = window;
    m_outputs.insert(display.configuration.id, state);
    auto displays = m_displayManager->displays();
    displays.append(display);
    m_displayManager->setDisplays(displays);
}

void Compositor::removeOutput(const QString &id)
{
    if (!m_outputs.contains(id) || m_outputs.size() <= 1)
        return;
    auto displays = m_displayManager->displays();
    displays.removeIf([&](const platform::Display &d) { return d.configuration.id == id; });
    if (std::none_of(displays.cbegin(), displays.cend(), [](const auto &d) {
            return d.configuration.enabled && d.configuration.primary;
        })) {
        for (auto &d : displays) {
            if (d.configuration.enabled) {
                d.configuration.primary = true;
                break;
            }
        }
    }
    auto state = m_outputs.take(id);
    m_displayManager->setDisplays(displays);
    delete state.xdgOutput;
    delete state.output;
}

void Compositor::syncOutputs()
{
    if (!m_initialized)
        return;
    QList<wm::WindowManager::Output> outputs;
    for (const platform::Display &display : m_displayManager->displays()) {
        const auto &c = display.configuration;
        auto &state = m_outputs[c.id];
        if (!c.enabled)
            continue;
        if (!state.output) {
            state.output = new QWaylandOutput(this, state.window);
            state.output->setSizeFollowsWindow(false);
        }
        auto *output = state.output;
        output->setManufacturer(QStringLiteral("B.QS"));
        output->setModel(display.description);
        output->setPhysicalSize(display.physicalSize);
        if (!state.xdgOutput) {
            state.xdgOutput = new QWaylandXdgOutputV1(output, m_xdgOutputManager);
            state.xdgOutput->setName(c.id);
            state.xdgOutput->setDescription(display.description);
        }
        const QSize logicalSize = c.geometry().size();
        if (state.xdgOutput->logicalSize() != logicalSize)
            QWaylandXdgOutputV1Private::get(state.xdgOutput)->sendLogicalSize(logicalSize);
        state.xdgOutput->setLogicalPosition(c.position);
        output->setPosition(c.position);
        output->setScaleFactor(qCeil(c.scale()));
        const auto advertised = output->modes();
        for (const auto &mode : display.modes) {
            if (!advertised.contains(mode))
                output->addMode(mode, mode == c.mode);
        }
        output->setCurrentMode(c.mode);
        state.xdgOutput->setLogicalSize(logicalSize);
        outputs.append({output, c.geometry(), c.geometry()});
        if (c.primary) {
            m_output = output;
            m_xdgOutput = state.xdgOutput;
            setDefaultOutput(output);
        }
    }
    m_windowManager->setOutputs(outputs, m_output);
    m_fractionalScale->update();
    m_shell->setOutputGeometry(m_displayManager->primaryGeometry());
    // Reassign views before removing globals, so clients get leave/enter and
    // frame callbacks from the surviving output.
    for (const auto &c : m_displayManager->configurations()) {
        if (c.enabled)
            continue;
        auto &state = m_outputs[c.id];
        delete state.xdgOutput;
        state.xdgOutput = nullptr;
        delete state.output;
        state.output = nullptr;
    }
    requestFullRepaint();
}

bool Compositor::render(Gl13Renderer *renderer, const QSize &pixelSize, qreal, bool allowIdleSkip)
{
    const QString id = m_displayManager->configurations().first().id;
    m_displayManager->updateMode(id, QWaylandOutputMode(pixelSize, m_displayManager->configurations().first().mode.refreshRate()));
    const bool rendered = renderFrame(renderer, id, allowIdleSkip);
    if (rendered)
        captureScreenshot(renderer, id);
    return rendered;
}

void Compositor::renderOutput(Gl13Renderer *renderer, const QString &id)
{
    renderFrame(renderer, id);
    captureScreenshot(renderer, id);
}

void Compositor::finishSubsurfaceFrame(const QString &id)
{
    const auto it = m_outputs.find(id.isEmpty() ? m_displayManager->configurations().first().id : id);
    if (it == m_outputs.end() || it->presentedSubsurfaces.isEmpty())
        return;
    for (const auto &surface : std::exchange(it->presentedSubsurfaces, {})) {
        if (surface && !surface->isDestroyed())
            surface->sendFrameCallbacks();
    }
    wl_display_flush_clients(display());
}

void Compositor::requestScreenshot()
{
    m_screenshotPending = true;
    m_screenshotParts.clear();
    m_shell->setSecretMarkHidden(true); // the mark must not land in a file programs can read
    // Every pixel of the next frame must come from this frame's drawing, and
    // a directly presented client buffer never reaches the GL framebuffer.
    requestFullRepaint();
}

/*!
 * Read back the frame just drawn for output \a id; once every enabled output
 * has one, stitch them by their layout and write the PNG on a worker thread.
 */
void Compositor::captureScreenshot(Gl13Renderer *renderer, const QString &id)
{
    if (!m_screenshotPending)
        return;
    if (!m_shell->allowsScreenshot()) {
        // A B.Secret prompt appeared between Print and this frame: drop the screenshot.
        m_screenshotPending = false;
        m_screenshotParts.clear();
        m_shell->setSecretMarkHidden(false);
        return;
    }
    const auto configurations = m_displayManager->configurations();
    const auto found = std::find_if(configurations.cbegin(), configurations.cend(),
                                    [&id](const auto &configuration) { return configuration.id == id; });
    if (found == configurations.cend() || !found->enabled)
        return;
    m_screenshotParts.insert(id, renderer->readPixels(found->mode.size()));
    for (const auto &configuration : configurations) {
        if (configuration.enabled && !m_screenshotParts.contains(configuration.id))
            return;
    }
    m_screenshotPending = false;
    m_shell->setSecretMarkHidden(false);

    const QRect desktop = m_displayManager->desktopGeometry();
    QImage screenshot(desktop.size(), QImage::Format_RGB32);
    screenshot.fill(Qt::black);
    {
        QPainter painter(&screenshot);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        for (const auto &configuration : configurations) {
            if (configuration.enabled)
                painter.drawImage(configuration.geometry().translated(-desktop.topLeft()),
                                  m_screenshotParts.value(configuration.id));
        }
    }
    m_screenshotParts.clear();

    QString folder = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (folder.isEmpty())
        folder = QDir::homePath();
    QDir().mkpath(folder);
    const QString path = QDir(folder).filePath(
            QStringLiteral("Screenshot %1.png").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss"))));
    // PNG compression takes a while on the blade; the desktop must not wait.
    auto *watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher, path] {
        const bool saved = watcher->result();
        watcher->deleteLater();
        if (saved)
            qInfo().noquote() << "B.QS saved a screenshot:" << path;
        else
            qWarning().noquote() << "B.QS could not save a screenshot to" << path;
        emit screenshotSaved(saved ? path : QString());
    });
    watcher->setFuture(QtConcurrent::run([screenshot, path] { return screenshot.save(path, "PNG"); }));
}

qreal Compositor::surfaceScale(QWaylandSurface *surface) const
{
    QRect rect;
    if (auto *window = m_windowManager->windowForSurface(surface))
        rect = window->clientRect();
    else {
        for (auto *popup : m_windowManager->popups()) {
            if (popup->surface() == surface) {
                rect = popup->surfaceRect();
                break;
            }
        }
    }
    qreal scale = 0;
    qreal fallback = 1;
    for (const auto &c : m_displayManager->configurations()) {
        if (c.enabled && c.primary)
            fallback = c.scale();
        if (c.enabled && c.geometry().intersects(rect))
            scale = qMax(scale, c.scale());
    }
    return scale > 0 ? scale : fallback;
}

bool Compositor::renderFrame(Gl13Renderer *renderer, const QString &id, bool allowIdleSkip)
{
    auto it = m_outputs.find(id);
    if (it == m_outputs.end() || !it->output)
        return false;
    auto &state = it.value();
    QWaylandOutput *output = state.output;
    platform::DisplayConfiguration configuration;
    for (const auto &c : m_displayManager->configurations()) {
        if (c.id == id)
            configuration = c;
    }
    const QRect outputRect = configuration.geometry();
    const QSize logicalSize = outputRect.size();
    const qreal devicePixelRatio = configuration.scale();
    m_windowManager->updateForFrame();
    m_windowManager->updateViewOutputs();
    m_fractionalScale->update();

    state.presentedSubsurfaces.clear();

    // Latch every client's newest buffer before drawing anything, so that a
    // surface which is not composited this frame still releases its buffers.
    const QList<wm::Window *> &windows = m_windowManager->windows();
    QRegion sceneDamage = m_windowManager->takeDamage() | m_shell->takeDamage();
    QHash<SurfaceView *, QList<SurfaceView *>> trees;
    QHash<quint64, SubsurfacePlacement> placements;
    const auto advanceTree = [&](SurfaceView *root, const QRect &clip) {
        root->advance();
        auto tree = root->subsurfaceTree();
        if (tree.size() <= 1)
            return;
        bool aboveRoot = false;
        for (qsizetype order = 0; order < tree.size(); ++order) {
            SurfaceView *view = tree.at(order);
            if (view == root) {
                aboveRoot = true;
                continue;
            }

            const QRect rect = view->surfaceRect();
            const QRect visible = clip.isValid() ? rect.intersected(clip) : rect;
            auto *surface = view->surface();
            const auto source = surface->sourceGeometry();
            const int scale = surface->bufferScale();
            const QRectF sample(source.topLeft() * scale, source.size() * scale);
            const bool advanced = view->advance();
            const bool opaque = view->isOpaque();
            const QRegion opaqueRegion = opaque
                    ? QRegion(QRect(QPoint(0, 0), surface->destinationSize()))
                    : (view->unscaledSource().isEmpty() ? QRegion() : view->declaredOpaqueRegion());
            placements.insert(view->id(), {rect, visible, sample, opaqueRegion, order, aboveRoot, opaque});
            const auto previous = m_subsurfacePlacements.find(view->id());
            if (previous == m_subsurfacePlacements.end()) {
                sceneDamage |= visible;
            } else {
                if (previous->rect != rect || previous->visible != visible
                    || previous->sample != sample || previous->opaque != opaque
                    || previous->opaqueRegion != opaqueRegion
                    || previous->order != order || previous->aboveRoot != aboveRoot)
                    sceneDamage |= QRegion(previous->visible) | visible;
                m_subsurfacePlacements.erase(previous);
            }
            if (advanced)
                sceneDamage |= view->currentSurfaceDamage().translated(rect.topLeft()) & visible;
        }
        trees.insert(root, std::move(tree));
    };
    for (wm::Window *window : windows)
        advanceTree(window->view(), window->clientRect());
    for (SurfaceView *popup : m_windowManager->popups())
        advanceTree(popup, {});
    SurfaceView *dragIcon = m_windowManager->dragIcon();
    if (dragIcon)
        advanceTree(dragIcon, {});
    for (const auto &previous : std::as_const(m_subsurfacePlacements))
        sceneDamage |= previous.visible;
    m_subsurfacePlacements = std::move(placements);

    // Each swap chain consumes its own pending damage and buffer-age history.
    for (auto &target : m_outputs)
        target.pendingDamage |= sceneDamage;
    QRegion damage = std::exchange(state.pendingDamage, QRegion());
    output->frameStarted();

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
        if (!window->view()->hasContent() || !window->frameRect().intersects(outputRect))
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
    const bool noPopups = m_windowManager->popups().isEmpty() && !dragIcon;
    bool directExact = false;
    bool directAttempted = false;
    if (exclusive && m_outputs.size() == 1 && m_directPresenter && devicePixelRatio == 1.0 && noPopups
        && !m_screenshotPending && !trees.contains(exclusive->view())) {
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
            state.fullRepaintFrames = kFullRepaintFrames;
            state.damageHistory.clear();
            if (output && direct == DirectPresentationResult::Presented)
                output->sendFrameCallbacks();
            return true;
        }
    }
    if (outputRect != state.lastGeometry) {
        state.lastGeometry = outputRect;
        state.fullRepaintFrames = kFullRepaintFrames;
    }
    if (state.fullRepaintFrames > 0) {
        --state.fullRepaintFrames;
        damage = QRegion(outputRect);
        state.damageHistory.clear();
    }
    damage &= QRegion(outputRect);

    if (allowIdleSkip && !state.window && !exclusive && !m_directPresentationActive
        && !m_screenshotPending && !m_forceFullRepaint && damage.isEmpty()) {
        for (wm::Window *window : windows) {
            if (!window->view()->hasContent() || !window->frameRect().intersects(outputRect))
                continue;
            const auto tree = trees.constFind(window->view());
            if (tree == trees.cend())
                continue;
            for (SurfaceView *view : tree.value()) {
                if (view != window->view()
                    && m_subsurfacePlacements.constFind(view->id())->visible.intersects(outputRect))
                    state.presentedSubsurfaces.append(view->surface());
            }
        }
        for (SurfaceView *popup : m_windowManager->popups()) {
            if (!popup->hasContent())
                continue;
            const auto tree = trees.constFind(popup);
            if (tree == trees.cend())
                continue;
            for (SurfaceView *view : tree.value()) {
                if (view != popup
                    && m_subsurfacePlacements.constFind(view->id())->visible.intersects(outputRect))
                    state.presentedSubsurfaces.append(view->surface());
            }
        }
        if (output)
            output->sendFrameCallbacks();
        return false;
    }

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
    if (age <= 0 || age - 1 > state.damageHistory.size()) {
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
            repaint |= state.damageHistory.at(index);
    }

    state.damageHistory.prepend(damage);
    while (state.damageHistory.size() > kDamageHistoryDepth)
        state.damageHistory.removeLast();

    if (repaint.rectCount() > kMaximumRepaintRects)
        repaint = QRegion(repaint.boundingRect());

    if (m_debugDamage) {
        qInfo().noquote() << "B.QS frame" << m_frameCount + 1 << "age" << age << "damage"
                          << damage.boundingRect() << damage.rectCount() << "rects, repaint"
                          << repaint.boundingRect() << repaint.rectCount() << "rects";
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

    // Direct presentation consumes the dma-buf without sampling a GL texture.
    // Import only when compositing, after revoking any lease so its displayed
    // image is preserved for the texture fallback. All views were advanced
    // above even if they are hidden, so their old buffers are still released.
    for (wm::Window *window : windows)
        renderer->syncSurface(window->view());
    for (SurfaceView *popup : m_windowManager->popups())
        renderer->syncSurface(popup);
    if (dragIcon)
        renderer->syncSurface(dragIcon);

    for (auto it = trees.cbegin(); it != trees.cend(); ++it) {
        for (SurfaceView *view : it.value()) {
            if (view != it.key() && m_subsurfacePlacements.constFind(view->id())->visible.intersects(outputRect))
                renderer->syncSurface(view);
        }
    }

    const auto drawTree = [&](SurfaceView *root) {
        const auto tree = trees.constFind(root);
        if (tree == trees.cend()) {
            renderer->drawSurface(root, root->surfaceRect(), root->surface()->sourceGeometry());
            return;
        }
        // A client that builds its window out of opaque tiles puts them above a
        // root surface of the same size: draw only what they leave exposed.
        const auto &views = tree.value();
        QList<QRect> exposed(views.size());
        QRegion covered;
        for (qsizetype i = views.size() - 1; i >= 0; --i) {
            const auto placement = m_subsurfacePlacements.constFind(views.at(i)->id());
            const bool placed = views.at(i) != root;
            const QRect visible = placed ? placement->visible : views.at(i)->surfaceRect();
            exposed[i] = (QRegion(visible) - covered).boundingRect();
            if (placed && !placement->opaqueRegion.isEmpty())
                covered |= placement->opaqueRegion.translated(placement->rect.topLeft()) & visible;
        }
        const QRect clip = renderer->clip();
        for (qsizetype i = 0; i < views.size(); ++i) {
            SurfaceView *view = views.at(i);
            const QRect rect = view->surfaceRect();
            const QRect shown = clip.isNull() ? exposed.at(i) : exposed.at(i) & clip;
            if (view == root) {
                if (shown.isEmpty())
                    continue;
                renderer->setClip(shown);
                renderer->drawSurface(view, rect, view->surface()->sourceGeometry());
            } else {
                const auto &placement = *m_subsurfacePlacements.constFind(view->id());
                if (!placement.visible.intersects(outputRect))
                    continue;
                renderer->setClip(shown);
                if (shown.isEmpty() || renderer->drawSurface(view, rect, placement.sample))
                    state.presentedSubsurfaces.append(view->surface());
            }
        }
        renderer->setClip(clip);
    };

    /*
     * Occlusion, walked from the front: a window whose whole decoration and
     * client area is already covered by opaque pixels above it is not drawn at
     * all. Only what B.QS can prove is opaque counts - its own frame, and a
     * client buffer without an alpha channel.
     */
    const QList<shell::Shell::Layer> layers = m_shell->layers();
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
        if (!window->view()->hasContent() || !window->frameRect().intersects(outputRect))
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
        const QRect clippedClient = window->clientRect() & window->presentationRect();
        if (viewIsOpaque(window->view())) {
            opaque |= QRegion(clippedClient);
        } else if (!window->view()->isViewportScaled()) {
            const QRegion viewOpaque = window->view()->declaredOpaqueRegion();
            if (!viewOpaque.isEmpty())
                opaque |= viewOpaque.translated(window->view()->surfaceRect().topLeft()) & QRegion(clippedClient);
        }
        if (const auto tree = trees.constFind(window->view()); tree != trees.cend()) {
            for (SurfaceView *sub : tree.value()) {
                if (sub == window->view())
                    continue;
                const auto &pl = *m_subsurfacePlacements.constFind(sub->id());
                if (!pl.opaqueRegion.isEmpty())
                    opaque |= pl.opaqueRegion.translated(pl.rect.topLeft()) & QRegion(pl.visible);
            }
        }
        covered |= opaque;
    }

    // Wallpaper and icons live below clients. Only exposed, damaged pixels may
    // sample the cached image; the exclusive fullscreen path covers all others.
    const QRegion desktopDamage = exclusive ? QRegion() : (repaint & outputRect) - covered;
    renderer->beginFrame(logicalSize, devicePixelRatio, m_shell->desktopColor(), repaint,
                         desktopDamage, outputRect.topLeft(), configuration.mode.size());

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
        drawTree(exclusive->view());
        renderer->clearClip();
        // A popup belongs to the window that opened it and is drawn above it --
        // a game's own menu must not vanish because the game went fullscreen.
        // The shell and everything behind still do not run.
        for (SurfaceView *popup : m_windowManager->popups()) {
            if (popup->hasContent())
                drawTree(popup);
        }
        if (dragIcon && dragIcon->hasContent())
            drawTree(dragIcon);
        renderer->endFrame();
        if (output)
            output->sendFrameCallbacks();
        return true;
    }

    if (!desktopDamage.isEmpty()) {
        if (auto *desktop = m_shell->desktopView(outputRect)) {
            const QImage &image = desktop->backingImage(devicePixelRatio);
            // Each exposed rectangle as a quad of its own size, sampling just
            // its part of the image - not the whole output cut down by a clip.
            for (const QRect &rect : desktopDamage) {
                const QRectF source(QPointF(rect.topLeft() - outputRect.topLeft()) * devicePixelRatio,
                                    QSizeF(rect.size()) * devicePixelRatio);
                renderer->drawImage(desktop, image, desktop->revision(), rect, desktop->revisionDamage(), source);
            }
        }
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
        drawTree(view);
        renderer->clearClip();
    }

    for (SurfaceView *popup : m_windowManager->popups()) {
        if (popup->hasContent())
            drawTree(popup);
    }

    // The shell is composited above every window, the way the Deskbar is always
    // reachable in BeOS.
    for (const shell::Shell::Layer &layer : layers) {
        if (!layer.geometry.intersects(outputRect))
            continue;
        const QImage &backingImage = layer.widget->backingImage(devicePixelRatio);
        const quint64 revision = layer.widget->revision();
        renderer->drawImage(layer.widget, backingImage, revision, layer.geometry,
                            layer.widget->revisionDamage());
    }

    if (dragIcon && dragIcon->hasContent())
        drawTree(dragIcon);

    renderer->endFrame();

    if (output)
        output->sendFrameCallbacks();
    return true;
}

void Compositor::requestFullRepaint()
{
    for (auto &state : m_outputs)
        state.fullRepaintFrames = kFullRepaintFrames;
    emit renderRequested();
}

void Compositor::setFullRepaint(bool enabled)
{
    Q_ASSERT(!m_initialized);
    m_forceFullRepaint = enabled || qEnvironmentVariableIsSet("BQS_FULL_REPAINT");
}

void Compositor::handleMousePress(const QPoint &position, Qt::MouseButton button)
{
    m_windowManager->endWindowCycle();
    m_pointerPosition = position;
    // Another button makes no difference to a drag.
    if (m_drag)
        return;
    if (m_x11Drop)
        m_x11Drop->cancel();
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

    if (!m_pointerGrab) {
        m_pointerGrab = m_windowManager->hitTest(position).view;
        m_grabButton = button;
    }

    forwardPointerMove(position);
    defaultSeat()->sendMousePressEvent(button);
}

void Compositor::handleMouseRelease(const QPoint &position, Qt::MouseButton button, Qt::MouseButtons buttons)
{
    m_pointerPosition = position;

    if (m_drag) {
        if (button != m_grabButton)
            return;
        moveDrag(position);
        dropDrag();
        m_pointerConsumed = buttons != Qt::NoButton;
        if (!m_pointerConsumed)
            forwardPointerMove(position);
        return;
    }

    if (m_x11Drag && button == m_grabButton) {
        moveX11Drag(position);
        m_x11Drop = std::exchange(m_x11Drag, nullptr);
        m_xwaylandManager->releaseX11Drag();
        finishPointerGrab(position, button, buttons);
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

    finishPointerGrab(position, button, buttons);
}

void Compositor::finishPointerGrab(const QPoint &position, Qt::MouseButton button, Qt::MouseButtons buttons)
{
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

    if (m_drag) {
        moveDrag(position);
        return;
    }
    if (m_x11Drag) {
        moveX11Drag(position);
        forwardPointerMove(position);
        return;
    }

    if (m_windowManager->pointerMove(position))
        return;
    if (m_shell->handlePointerMove(position) || m_pointerConsumed)
        return;

    forwardPointerMove(position);
}

//! True if the client of \a drag has the pointer, for as long as a button is down.
bool Compositor::mayDrag(const Drag *drag) const
{
    const QWaylandSurface *grabbed = m_pointerGrab ? m_pointerGrab->surface() : nullptr;
    return !m_drag && !m_x11Drag && !m_windowManager->isInteracting() && grabbed
            && grabbed->waylandClient() == drag->client();
}

/*!
 * Let \a drag have the pointer, if its client has it now.
 *
 * The client gets no more pointer events, also not the release of the button:
 * the drag has taken its place, as wl_data_device.start_drag has it.
 */
void Compositor::startDrag(Drag *drag)
{
    if (!mayDrag(drag)) {
        drag->cancel();
        return;
    }

    m_drag = drag;
    m_pointerGrab = nullptr;
    defaultSeat()->setMouseFocus(nullptr);
    // Nobody has the focus to receive it, but the seat counts its buttons.
    defaultSeat()->sendMouseReleaseEvent(m_grabButton);
    m_windowManager->setDragIcon(drag->icon(), m_pointerPosition);
    updateDragModifiers(nullptr, false);
    connect(drag, &Drag::ended, this, [this] {
        m_drag = nullptr;
        m_dragToplevel = nullptr;
        m_windowManager->setDragIcon(nullptr);
        // Unless the button was just released, it is still down.
        m_pointerConsumed = true;
        emit renderRequested();
        emit cursorShapeChanged();
    });
    moveDrag(m_pointerPosition);
    emit cursorShapeChanged();
}

void Compositor::moveDrag(const QPoint &position)
{
    m_windowManager->moveDragIcon(position);

    wm::Window *dragged = nullptr;
    if (m_dragToplevel && m_dragToplevel->xdgSurface())
        dragged = m_windowManager->windowForSurface(m_dragToplevel->xdgSurface()->surface());
    if (dragged) {
        dragged->setPosition(position - m_dragOffset);
        dragged->markPlaced();
        emit renderRequested();
    }

    SurfaceView *view = m_shell->coversPoint(position) ? nullptr : m_windowManager->hitTest(position, dragged).view;
    QWaylandSurface *surface = view ? view->surface() : nullptr;
    if (surface && !m_drag->concerns(surface->waylandClient()))
        surface = nullptr;
    const QPoint local = surface ? view->mapToSurface(position) : QPoint();
    if (surface != m_drag->surface()) {
        DragTarget *target = nullptr;
        if (surface && m_xwaylandServer && surface->waylandClient() == m_xwaylandServer->client())
            target = m_xwaylandManager ? m_xwaylandManager->enterDrag(m_drag, surface) : nullptr;
        else if (surface)
            target = m_dataDevice->enterDrag(m_drag, surface, local);
        m_drag->enter(surface, target);
    }
    m_drag->move(local);
}

/*!
 * Watch \a drag, if the X11 client that began it has the pointer.
 *
 * Unlike with a Wayland client it keeps the pointer: it finds X11 windows by
 * itself, draws the picture, and knows Escape and the modifiers.
 */
void Compositor::startX11Drag(Drag *drag)
{
    if (!mayDrag(drag)) {
        drag->cancel();
        return;
    }
    m_x11Drag = drag;
    connect(drag, &Drag::ended, this, [this, drag] {
        if (m_x11Drag == drag)
            m_x11Drag = nullptr;
        if (m_x11Drop != drag)
            return;
        m_x11Drop = nullptr;
        if (!m_pointerGrab)
            handleMouseMove(m_pointerPosition);
    });
    moveX11Drag(m_pointerPosition);
}

void Compositor::moveX11Drag(const QPoint &position)
{
    SurfaceView *view = m_shell->coversPoint(position) ? nullptr : m_windowManager->hitTest(position).view;
    QWaylandSurface *surface = m_xwaylandManager->moveX11Drag(view ? view->surface() : nullptr);
    const QPoint local = surface ? view->mapToSurface(position) : QPoint();
    if (surface != m_x11Drag->surface())
        m_x11Drag->enter(surface, surface ? m_dataDevice->enterDrag(m_x11Drag, surface, local) : nullptr);
    m_x11Drag->move(local);
}

void Compositor::dropDrag()
{
    if (m_drag->drop())
        return;
    // A window dropped where nobody takes it stays there.
    XdgToplevelDrag *toplevelDrag = m_dragToplevel ? m_xdgToplevelDragManager->activeDrag() : nullptr;
    if (toplevelDrag) {
        toplevelDrag->completeDropOnDesktop();
        m_drag->end();
    } else {
        m_drag->cancel();
    }
}

//! \a event, if any, has yet to make its change to the keyboard's state.
void Compositor::updateDragModifiers(const QKeyEvent *event, bool pressed)
{
    if (!m_drag)
        return;
    Qt::KeyboardModifiers modifiers;
    if (event) {
        modifiers = event->modifiers();
        if (event->key() == Qt::Key_Shift)
            modifiers.setFlag(Qt::ShiftModifier, pressed);
        else if (event->key() == Qt::Key_Control)
            modifiers.setFlag(Qt::ControlModifier, pressed);
    } else if (xkb_state *state = QWaylandKeyboardPrivate::get(defaultSeat()->keyboard())->xkbState()) {
        modifiers = QXkbCommon::modifiers(state);
    }
    m_drag->setModifiers(modifiers);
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
    SeatKeyboard *keyboard = seatKeyboard();
    if (!keyboard || event->isAutoRepeat())
        return;
    if (!m_ownsInput) {
        keyboard->queueModifierSync();
        return;
    }

    const uint32_t state =
        pressed ? uint32_t(WL_KEYBOARD_KEY_STATE_PRESSED) : uint32_t(WL_KEYBOARD_KEY_STATE_RELEASED);
    QWaylandKeyboardPrivate *state_ = QWaylandKeyboardPrivate::get(keyboard);
    state_->keyEvent(event->nativeScanCode(), state);
    state_->maybeUpdateKeymap();
    state_->updateModifierState(event->nativeScanCode(), state);
    keyboard->syncModifiers();
}

/*!
 * Give a key B.QS read from evdev itself its Qt key, text and modifiers.
 *
 * A platform plugin does this for nested B.QS. On KMS the input backend only
 * knows scan codes, so the shell saw no letters at all: the launcher's search
 * field stayed empty and Super+D had no Super. Translate through the seat's own
 * xkb state - the keymap clients are given - before that state takes the key,
 * which is the order Qt's platform plugins use.
 */
std::unique_ptr<QKeyEvent> Compositor::translateKey(const QKeyEvent *event, bool pressed) const
{
    QWaylandKeyboard *keyboard = defaultSeat() ? defaultSeat()->keyboard() : nullptr;
    if (!m_ownsInput || !keyboard)
        return nullptr;
    xkb_state *state = QWaylandKeyboardPrivate::get(keyboard)->xkbState();
    if (!state)
        return nullptr;

    const xkb_keycode_t code = event->nativeScanCode();
    const xkb_keysym_t keysym = xkb_state_key_get_one_sym(state, code);
    if (keysym == XKB_KEY_NoSymbol)
        return nullptr;
    const Qt::KeyboardModifiers modifiers = QXkbCommon::modifiers(state, keysym);
    const int key = QXkbCommon::keysymToQtKey(keysym, modifiers, state, code);
    const QString text = pressed ? QXkbCommon::lookupString(state, code) : QString();
    return std::make_unique<QKeyEvent>(pressed ? QEvent::KeyPress : QEvent::KeyRelease, key, modifiers,
                                       event->nativeScanCode(), keysym, event->nativeModifiers(), text,
                                       event->isAutoRepeat());
}

void Compositor::consumeKeyPress(const QKeyEvent *event)
{
    if (event->isAutoRepeat())
        return;

    const quint32 code = event->nativeScanCode();
    m_shellKeys.insert(code);
    // Qt's held-key list goes into wl_keyboard.enter on a focus change.
    // Keep compositor shortcuts out of it, while retaining XKB modifier state.
    if (code)
        QWaylandKeyboardPrivate::get(defaultSeat()->keyboard())->keyEvent(code, WL_KEYBOARD_KEY_STATE_RELEASED);
}

void Compositor::handleKeyPress(QKeyEvent *event)
{
    const std::unique_ptr<QKeyEvent> translated = translateKey(event, true);
    QKeyEvent *key = translated ? translated.get() : event;
    updateKeyboardState(key, true);
    if (!key->isAutoRepeat())
        m_shellKeys.remove(key->nativeScanCode());
    else if (m_shellKeys.contains(key->nativeScanCode()))
        return;

    const auto modifiers = key->modifiers();
    if ((key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab)
        && (modifiers == Qt::AltModifier || modifiers == (Qt::AltModifier | Qt::ShiftModifier))) {
        consumeKeyPress(key);
        if (!key->isAutoRepeat())
            m_shell->cycleWindows(modifiers.testFlag(Qt::ShiftModifier));
        return;
    }
    if (key->key() == Qt::Key_Alt && !key->isAutoRepeat())
        m_windowManager->endWindowCycle();

    if (m_drag && key->key() == Qt::Key_Escape) {
        consumeKeyPress(key);
        m_drag->cancel();
        return;
    }
    updateDragModifiers(key, true);

    if (key->key() == Qt::Key_Print) {
        // Never while a B.Secret prompt is up: it can show a recovery key.
        if (!key->isAutoRepeat() && m_shell->allowsScreenshot())
            requestScreenshot();
        consumeKeyPress(key);
        return;
    }
    if (m_shell->handleKeyPress(key)) {
        consumeKeyPress(key);
        return;
    }

    defaultSeat()->sendKeyPressEvent(key->nativeScanCode());
}

void Compositor::handleKeyRelease(QKeyEvent *event)
{
    const std::unique_ptr<QKeyEvent> translated = translateKey(event, false);
    QKeyEvent *key = translated ? translated.get() : event;
    updateKeyboardState(key, false);
    updateDragModifiers(key, false);
    if (key->key() == Qt::Key_Alt && !key->isAutoRepeat())
        m_windowManager->endWindowCycle();
    if (m_shellKeys.contains(key->nativeScanCode())) {
        if (!key->isAutoRepeat()) {
            m_shellKeys.remove(key->nativeScanCode());
            m_shell->handleKeyRelease(key);
        }
        return;
    }
    defaultSeat()->sendKeyReleaseEvent(key->nativeScanCode());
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
    if (m_clientHidCursor && !m_drag && !m_windowManager->isInteracting()
        && m_windowManager->hitTest(position).view)
        return Qt::BlankCursor;

    return m_windowManager->cursorShape(position);
}

QWaylandKeyboard *Compositor::createKeyboardDevice(QWaylandSeat *seat)
{
    return new SeatKeyboard(seat);
}

SeatKeyboard *Compositor::seatKeyboard() const
{
    // createKeyboardDevice() makes every keyboard this compositor has.
    return defaultSeat() ? static_cast<SeatKeyboard *>(defaultSeat()->keyboard()) : nullptr;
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
        m_xwaylandManager = new XWaylandManager(this, m_windowManager, m_dataDevice.get(), m_primarySelection.get(),
                                                m_xwaylandServer, this);
        connect(m_xwaylandManager, &XWaylandManager::dragRequested, this, &Compositor::startX11Drag);
        connect(m_xwaylandManager, &XWaylandManager::x11DragChanged, this, [this] {
            if (m_x11Drag)
                moveX11Drag(m_pointerPosition);
        });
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
    // The surface below still has a drag over it, and gets the pointer back after that.
    if (!m_pointerGrab && m_x11Drop)
        view = nullptr;

    // A locked pointer does not move: its client steers by relative motion alone, and a
    // wl_pointer.motion carrying the frozen position ahead of a button makes it compute
    // a delta back to that position (SDL turns it into a jump of the view on every
    // click). Focus is already established, so there is nothing to deliver.
    if (view && m_pointerConstraints && defaultSeat()->mouseFocus() == view
            && m_pointerConstraints->isLocked(view->surface()))
        return;

    defaultSeat()->sendMouseMoveEvent(view, view ? view->mapToSurface(position) : position, position);
}

} // namespace bqs
