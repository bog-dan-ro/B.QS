#include "platform/backend/DrmDesktop.hpp"

#include "compositor/Compositor.hpp"
#include "platform/backend/DrmMode.hpp"
#include "platform/CursorTheme.hpp"
#include "platform/SeatSession.hpp"
#include "platform/input/LibinputSeat.hpp"
#include "renderer/Gl13Renderer.hpp"

#include <QElapsedTimer>
#include <QSocketNotifier>
#include <QTimer>
#include <QSet>
#include <EGL/eglext.h>
#include <gbm.h>
#include <xf86drm.h>
#include <drm_fourcc.h>
#include <poll.h>
#include <sys/mman.h>
#include <algorithm>
#include <cerrno>
#include <cstring>

namespace bqs {

struct DrmDesktop::Head
{
    DrmDesktop *desktop = nullptr;
    QString id;
    uint32_t connector = 0;
    uint32_t crtc = 0;
    drmModeCrtc *saved = nullptr;
    QList<uint32_t> savedConnectors;
    QList<drmModeModeInfo> modes;
    drmModeModeInfo mode = {};
    gbm_surface *gbmSurface = nullptr;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    std::unique_ptr<Gl13Renderer> renderer;
    gbm_bo *front = nullptr;
    gbm_bo *pending = nullptr;
    QHash<gbm_bo *, uint32_t> framebuffers;
    bool enabled = true;
    bool modeset = true;
    bool dirty = true;
    uint32_t cursorHandle = 0;
    uint64_t cursorSize = 0;
    uint32_t cursorPitch = 0;
    void *cursorMap = MAP_FAILED;
    Qt::CursorShape cursorShape = Qt::CustomCursor;
};

DrmDesktop::DrmDesktop(Compositor *compositor, int fd, platform::SeatSession *session, QObject *parent)
    : QObject(parent), m_compositor(compositor), m_fd(fd), m_session(session)
{
}

DrmDesktop::~DrmDesktop()
{
    m_active = false;
    delete m_seat;
    delete m_notifier;
    drainFlips();
    for (auto &head : m_heads) {
        drmModeSetCursor(m_fd, head->crtc, 0, 0, 0);
        if (head->saved) {
            drmModeSetCrtc(m_fd, head->saved->crtc_id, head->saved->buffer_id, head->saved->x, head->saved->y,
                          head->savedConnectors.data(), head->savedConnectors.size(),
                          head->saved->mode_valid ? &head->saved->mode : nullptr);
            drmModeFreeCrtc(head->saved);
        }
        if (head->context != EGL_NO_CONTEXT && head->surface != EGL_NO_SURFACE)
            eglMakeCurrent(m_display, head->surface, head->surface, head->context);
        head->renderer.reset();
        destroySurface(*head);
        if (head->context != EGL_NO_CONTEXT)
            eglDestroyContext(m_display, head->context);
        if (head->cursorMap != MAP_FAILED)
            munmap(head->cursorMap, head->cursorSize);
        if (head->cursorHandle) {
            drm_mode_destroy_dumb destroy = {};
            destroy.handle = head->cursorHandle;
            drmIoctl(m_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);
        }
    }
    if (m_display != EGL_NO_DISPLAY) {
        eglMakeCurrent(m_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglTerminate(m_display);
    }
    if (m_gbm)
        gbm_device_destroy(m_gbm);
}

bool DrmDesktop::start(const QSize &requestedMode)
{
    drmModeRes *resources = drmModeGetResources(m_fd);
    if (!resources)
        return false;
    QList<QList<uint32_t>> candidates(resources->count_connectors);
    for (int i = 0; i < resources->count_connectors; ++i) {
        drmModeConnector *connector = drmModeGetConnector(m_fd, resources->connectors[i]);
        if (!connector)
            continue;
        if (connector->connection == DRM_MODE_CONNECTED && connector->count_modes > 0) {
            uint32_t current = 0;
            for (int e = 0; e < connector->count_encoders; ++e) {
                drmModeEncoder *encoder = drmModeGetEncoder(m_fd, connector->encoders[e]);
                if (!encoder)
                    continue;
                if (encoder->encoder_id == connector->encoder_id)
                    current = encoder->crtc_id;
                for (int c = 0; c < resources->count_crtcs && c < 32; ++c) {
                    if ((encoder->possible_crtcs & (1u << c)) && !candidates[i].contains(resources->crtcs[c]))
                        candidates[i].append(resources->crtcs[c]);
                }
                drmModeFreeEncoder(encoder);
            }
            if (current && candidates[i].removeOne(current))
                candidates[i].prepend(current);
        }
        drmModeFreeConnector(connector);
    }
    const auto assignments = assignCrtcs(candidates);
    int x = 0;
    for (int i = 0; i < resources->count_connectors; ++i) {
        drmModeConnector *connector = drmModeGetConnector(m_fd, resources->connectors[i]);
        if (!connector)
            continue;
        if (connector->connection != DRM_MODE_CONNECTED || connector->count_modes == 0) {
            drmModeFreeConnector(connector);
            continue;
        }
        const uint32_t crtc = assignments[i];
        if (!crtc) {
            qWarning() << "B.QS has no free CRTC for connector" << connector->connector_id;
            drmModeFreeConnector(connector);
            continue;
        }
        auto head = std::make_unique<Head>();
        head->desktop = this;
        head->connector = connector->connector_id;
        head->crtc = crtc;
        head->id = QStringLiteral("%1-%2").arg(QString::fromLatin1(drmModeGetConnectorTypeName(connector->connector_type)))
                    .arg(connector->connector_type_id);
        head->saved = drmModeGetCrtc(m_fd, crtc);
        // Restore the original routing, including a previously cloned connector.
        for (int j = 0; j < resources->count_connectors; ++j) {
            drmModeConnector *original = drmModeGetConnector(m_fd, resources->connectors[j]);
            if (!original)
                continue;
            drmModeEncoder *encoder = original->encoder_id ? drmModeGetEncoder(m_fd, original->encoder_id) : nullptr;
            if (encoder && encoder->crtc_id == crtc)
                head->savedConnectors.append(original->connector_id);
            if (encoder)
                drmModeFreeEncoder(encoder);
            drmModeFreeConnector(original);
        }
        head->mode = connector->modes[0];
        bool selected = false;
        for (int m = 0; m < connector->count_modes; ++m) {
            const auto &mode = connector->modes[m];
            head->modes.append(mode);
            if ((!requestedMode.isEmpty() && waylandMode(mode).size() == requestedMode
                 && (!selected || waylandMode(mode).refreshRate() > waylandMode(head->mode).refreshRate()))
                || (requestedMode.isEmpty() && !selected && (mode.type & DRM_MODE_TYPE_PREFERRED))) {
                head->mode = mode;
                selected = true;
            }
        }
        QList<QWaylandOutputMode> modes;
        for (const auto &mode : head->modes) {
            if (!modes.contains(waylandMode(mode)))
                modes.append(waylandMode(mode));
        }
        const auto mode = waylandMode(head->mode);
        m_compositor->addOutput({{head->id, mode, {x, 0}, 96, true, m_heads.empty()},
                                tr("%1 display").arg(head->id), {int(connector->mmWidth), int(connector->mmHeight)}, modes});
        x += mode.size().width();
        m_heads.push_back(std::move(head));
        drmModeFreeConnector(connector);
    }
    drmModeFreeResources(resources);
    if (m_heads.empty())
        return false;
    m_gbm = gbm_create_device(m_fd);
    if (!m_gbm)
        return false;
    m_display = eglGetPlatformDisplay(EGL_PLATFORM_GBM_KHR, m_gbm, nullptr);
    if (m_display == EGL_NO_DISPLAY || !eglInitialize(m_display, nullptr, nullptr) || !eglBindAPI(EGL_OPENGL_API))
        return false;
    const EGLint attributes[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
                                  EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
    EGLint count = 0;
    eglChooseConfig(m_display, attributes, nullptr, 0, &count);
    QList<EGLConfig> configs(count);
    if (!count || !eglChooseConfig(m_display, attributes, configs.data(), count, &count))
        return false;
    for (auto config : configs) {
        EGLint visual = 0;
        eglGetConfigAttrib(m_display, config, EGL_NATIVE_VISUAL_ID, &visual);
        if (visual == GBM_FORMAT_XRGB8888) {
            m_config = config;
            break;
        }
    }
    if (!m_config)
        return false;
    for (auto &head : m_heads) {
        QString error;
        if (!createSurface(*head, waylandMode(head->mode), &error)) {
            qCritical().noquote() << error;
            return false;
        }
    }
    m_compositor->setFullRepaint(true);
    m_compositor->displayManager()->setApplyHandler([this](const auto &c, QString *error) { return apply(c, error); });
    m_compositor->initialize();
    m_notifier = new QSocketNotifier(m_fd, QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, &DrmDesktop::handleEvents);
    connect(m_compositor, &Compositor::renderRequested, this, &DrmDesktop::scheduleFrame);
    m_seat = new platform::LibinputSeat(m_compositor, m_session, this);
    if (!m_seat->start(m_compositor->displayManager()->desktopGeometry()))
        return false;
    m_compositor->setOwnsInput(true);
    connect(m_seat, &platform::LibinputSeat::pointerMoved, this, [this] { updateCursor(); });
    connect(m_compositor, &Compositor::cursorShapeChanged, this, &DrmDesktop::updateCursor);
    if (m_session) {
        connect(m_session, &platform::SeatSession::activeChanged, this, [this](bool active) {
            m_active = active;
            m_seat->setSuspended(!active);
            m_notifier->setEnabled(active);
            if (active) {
                if (drmSetMaster(m_fd) != 0 && drmIsMaster(m_fd) != 1) {
                    qWarning() << "B.QS could not regain DRM master:" << strerror(errno);
                    m_active = false;
                    m_seat->setSuspended(true);
                    return;
                }
                drainFlips();
                for (auto &head : m_heads) {
                    // A flip interrupted by a VT switch need not deliver an
                    // event. Disable its scanout before releasing that buffer.
                    if (head->pending && !drmModeSetCrtc(m_fd, head->crtc, 0, 0, 0, nullptr, 0, nullptr)) {
                        gbm_surface_release_buffer(head->gbmSurface, head->pending);
                        head->pending = nullptr;
                    }
                    head->modeset = true;
                    head->cursorShape = Qt::CustomCursor;
                }
                m_compositor->requestFullRepaint();
            }
        });
    }
    QString error;
    if (!m_compositor->displayManager()->restoreSaved(&error))
        qInfo().noquote() << "B.QS uses the default display layout:" << error;
    renderFrames();
    for (const auto &head : m_heads) {
        if (head->enabled && head->modeset) {
            qCritical() << "B.QS could not activate" << head->id;
            return false;
        }
    }
    scheduleFrame();
    return true;
}

bool DrmDesktop::createSurface(Head &head, const QWaylandOutputMode &mode, QString *error)
{
    const auto found = std::find_if(head.modes.cbegin(), head.modes.cend(), [&](const auto &m) { return waylandMode(m) == mode; });
    if (found == head.modes.cend())
        return false;
    gbm_surface *surface = gbm_surface_create(m_gbm, mode.size().width(), mode.size().height(), GBM_FORMAT_XRGB8888,
                                              GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING);
    EGLSurface eglSurface = surface ? eglCreatePlatformWindowSurface(m_display, m_config, surface, nullptr) : EGL_NO_SURFACE;
    if (head.context == EGL_NO_CONTEXT)
        head.context = eglCreateContext(m_display, m_config, EGL_NO_CONTEXT, nullptr);
    if (!surface || eglSurface == EGL_NO_SURFACE || head.context == EGL_NO_CONTEXT
        || !eglMakeCurrent(m_display, eglSurface, eglSurface, head.context)) {
        if (eglSurface != EGL_NO_SURFACE)
            eglDestroySurface(m_display, eglSurface);
        if (surface)
            gbm_surface_destroy(surface);
        if (error)
            *error = tr("Could not create a scanout surface for %1.").arg(head.id);
        return false;
    }
    // Allocate the replacement before retiring the old swap chain.
    destroySurface(head);
    head.gbmSurface = surface;
    head.surface = eglSurface;
    head.mode = *found;
    eglMakeCurrent(m_display, head.surface, head.surface, head.context);
    if (!head.renderer) {
        head.renderer = std::make_unique<Gl13Renderer>();
        if (!head.renderer->initialize())
            return false;
    }
    eglSwapInterval(m_display, 0);
    head.modeset = true;
    return true;
}

void DrmDesktop::destroySurface(Head &head)
{
    // A head's context and texture cache survive resolution changes.
    if (head.gbmSurface) {
        if (head.front)
            gbm_surface_release_buffer(head.gbmSurface, head.front);
        if (head.pending)
            gbm_surface_release_buffer(head.gbmSurface, head.pending);
        head.front = head.pending = nullptr;
        for (uint32_t fb : head.framebuffers)
            drmModeRmFB(m_fd, fb);
        head.framebuffers.clear();
    }
    if (head.surface != EGL_NO_SURFACE) {
        eglDestroySurface(m_display, head.surface);
        head.surface = EGL_NO_SURFACE;
    }
    if (head.gbmSurface) {
        gbm_surface_destroy(head.gbmSurface);
        head.gbmSurface = nullptr;
    }
}

bool DrmDesktop::apply(const platform::DisplayManager::Configurations &configurations, QString *error)
{
    if (!m_active || !drainFlips()) {
        if (error)
            *error = tr("The display session is inactive or a page flip is still pending.");
        return false;
    }
    for (const auto &c : configurations) {
        auto found = std::find_if(m_heads.begin(), m_heads.end(), [&](const auto &h) { return h->id == c.id; });
        if (found == m_heads.end())
            return false;
        Head &head = **found;
        if (!c.enabled || waylandMode(head.mode) != c.mode) {
            if (drmModeSetCrtc(m_fd, head.crtc, 0, 0, 0, nullptr, 0, nullptr)) {
                if (error)
                    *error = tr("Could not release %1 for a mode change: %2").arg(c.id, QString::fromLocal8Bit(strerror(errno)));
                return false;
            }
            head.modeset = true;
        }
        const bool wasEnabled = head.enabled;
        head.enabled = c.enabled;
        if (c.enabled && waylandMode(head.mode) != c.mode && !createSurface(head, c.mode, error))
            return false;
        head.modeset = head.modeset || !wasEnabled;
        head.dirty = true;
    }
    // Present each enabled head synchronously so a rejected modeset can be rolled back.
    m_validating = true;
    renderFrames();
    m_validating = false;
    for (const auto &head : m_heads) {
        if (head->enabled && head->modeset) {
            if (error)
                *error = tr("The driver rejected the mode on %1.").arg(head->id);
            return false;
        }
    }
    return true;
}

void DrmDesktop::scheduleFrame()
{
    for (auto &head : m_heads)
        head->dirty = true;
    if (m_scheduled || !m_active)
        return;
    m_scheduled = true;
    QTimer::singleShot(0, this, &DrmDesktop::renderFrames);
}

void DrmDesktop::renderFrames()
{
    m_scheduled = false;
    if (!m_active)
        return;
    for (auto &h : m_heads) {
        Head &head = *h;
        if (!head.enabled || head.pending || !head.dirty || (m_validating && !head.modeset))
            continue;
        if (!eglMakeCurrent(m_display, head.surface, head.surface, head.context))
            continue;
        if (m_validating) {
            glDisable(GL_SCISSOR_TEST);
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
        } else {
            m_compositor->renderOutput(head.renderer.get(), head.id);
        }
        if (!eglSwapBuffers(m_display, head.surface))
            continue;
        gbm_bo *bo = gbm_surface_lock_front_buffer(head.gbmSurface);
        if (!bo)
            continue;
        uint32_t fb = head.framebuffers.value(bo);
        if (!fb) {
            const uint32_t handles[4] = {gbm_bo_get_handle(bo).u32};
            const uint32_t strides[4] = {gbm_bo_get_stride(bo)};
            const uint32_t offsets[4] = {};
            if (drmModeAddFB2(m_fd, gbm_bo_get_width(bo), gbm_bo_get_height(bo), GBM_FORMAT_XRGB8888,
                             handles, strides, offsets, &fb, 0)) {
                gbm_surface_release_buffer(head.gbmSurface, bo);
                continue;
            }
            head.framebuffers.insert(bo, fb);
        }
        if (head.modeset) {
            if (drmModeSetCrtc(m_fd, head.crtc, fb, 0, 0, &head.connector, 1, &head.mode)) {
                qWarning() << "B.QS modeset failed on" << head.id << strerror(errno);
                gbm_surface_release_buffer(head.gbmSurface, bo);
                continue;
            }
            if (head.front)
                gbm_surface_release_buffer(head.gbmSurface, head.front);
            head.front = bo;
            head.modeset = false;
        } else if (!drmModePageFlip(m_fd, head.crtc, fb, DRM_MODE_PAGE_FLIP_EVENT, &head)) {
            head.pending = bo;
        } else {
            gbm_surface_release_buffer(head.gbmSurface, bo);
            qWarning() << "B.QS page flip failed on" << head.id << strerror(errno);
            continue;
        }
        if (!m_validating)
            m_compositor->finishSubsurfaceFrame(head.id);
        head.dirty = false;
    }
    updateCursor();
}

void DrmDesktop::handleEvents()
{
    drmEventContext events = {};
    events.version = 2;
    events.page_flip_handler = [](int, unsigned, unsigned, unsigned, void *data) {
        auto &head = *static_cast<Head *>(data);
        head.desktop->flipComplete(head);
    };
    drmHandleEvent(m_fd, &events);
}

void DrmDesktop::flipComplete(Head &head)
{
    if (!head.pending)
        return;
    if (head.front)
        gbm_surface_release_buffer(head.gbmSurface, head.front);
    head.front = head.pending;
    head.pending = nullptr;
    if (head.dirty && m_active && !m_scheduled) {
        m_scheduled = true;
        QTimer::singleShot(0, this, &DrmDesktop::renderFrames);
    }
}

bool DrmDesktop::drainFlips()
{
    QElapsedTimer timer;
    timer.start();
    while (std::any_of(m_heads.cbegin(), m_heads.cend(), [](const auto &h) { return h->pending != nullptr; })) {
        pollfd fd = {m_fd, POLLIN, 0};
        if (timer.elapsed() > 500 || poll(&fd, 1, 50) <= 0)
            return false;
        handleEvents();
    }
    return true;
}

void DrmDesktop::updateCursor()
{
    if (!m_seat || !m_active)
        return;
    const QPoint position = m_seat->pointerPosition();
    const auto shape = m_compositor->cursorShape(position);
    const auto &sprite = platform::cursorSprite(shape);
    for (auto &head : m_heads) {
        platform::DisplayConfiguration configuration;
        for (const auto &c : m_compositor->displayManager()->configurations()) {
            if (c.id == head->id)
                configuration = c;
        }
        if (!head->enabled || !configuration.geometry().contains(position) || shape == Qt::BlankCursor) {
            drmModeSetCursor(m_fd, head->crtc, 0, 0, 0);
            head->cursorShape = Qt::CustomCursor;
            continue;
        }
        if (!head->cursorHandle) {
            drm_mode_create_dumb create = {};
            create.width = create.height = 64;
            create.bpp = 32;
            if (drmIoctl(m_fd, DRM_IOCTL_MODE_CREATE_DUMB, &create))
                continue;
            head->cursorHandle = create.handle;
            head->cursorSize = create.size;
            head->cursorPitch = create.pitch;
            drm_mode_map_dumb map = {};
            map.handle = create.handle;
            if (!drmIoctl(m_fd, DRM_IOCTL_MODE_MAP_DUMB, &map))
                head->cursorMap = mmap(nullptr, create.size, PROT_READ | PROT_WRITE, MAP_SHARED, m_fd, map.offset);
        }
        if (head->cursorMap == MAP_FAILED)
            continue;
        if (head->cursorShape != shape) {
            memset(head->cursorMap, 0, head->cursorSize);
            const QImage image = sprite.image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            // Use the pitch returned by CREATE_DUMB; drivers can align rows.
            const int pitch = int(head->cursorPitch);
            for (int y = 0; y < qMin(64, image.height()); ++y)
                memcpy(static_cast<char *>(head->cursorMap) + y * pitch, image.constScanLine(y), qMin(64, image.width()) * 4);
            drmModeSetCursor(m_fd, head->crtc, head->cursorHandle, 64, 64);
            head->cursorShape = shape;
        }
        const QPoint local = ((position - configuration.position) * configuration.scale()) - sprite.hotspot;
        drmModeMoveCursor(m_fd, head->crtc, local.x(), local.y());
    }
}

} // namespace bqs
