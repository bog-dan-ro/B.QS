#include "platform/backend/KmsBackend.hpp"
#include "platform/backend/DrmDesktop.hpp"
#include "platform/backend/DrmMode.hpp"

#include "compositor/Compositor.hpp"
#include "platform/CursorTheme.hpp"
#include "platform/DmabufImport.hpp"
#include "platform/SeatSession.hpp"
#include "platform/input/LibinputSeat.hpp"

#include <algorithm>

#include <QDebug>
#include <QElapsedTimer>
#include <QSocketNotifier>
#include <QTimer>

#include <EGL/eglext.h>
#include <gbm.h>
#include <sys/mman.h>
#include <xf86drm.h>
#include <drm_fourcc.h>
#include <wayland-server-core.h>
#ifdef BQS_HAVE_WILDCAT_DRM
#include <wildcat_drm.h>
#endif

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace bqs {
namespace {

//! The one format the Wildcat scanout planes take, and the only one B.QS needs.
constexpr uint32_t kFormat = GBM_FORMAT_XRGB8888;

//! What a driver without DRM_CAP_CURSOR_* is entitled to assume.
constexpr uint64_t kDefaultCursorSize = 64;

/*
 * drmIoctl() retries both EINTR and EAGAIN.  PRESENT and the PRESENT_COPY
 * bootstrap say that the producer has not emitted its FRAME boundary yet with
 * ENODATA since Wildcat ABI 1.73, and with EAGAIN before it.  Preserve either
 * result for the event loop while retaining the conventional EINTR retry.
 */
bool frameNotReady(int error)
{
    return error == ENODATA || error == EAGAIN;
}

int wildcatIoctl(int fd, unsigned long request, void *argument)
{
    int result;

    do {
        result = ::ioctl(fd, request, argument);
    } while (result < 0 && errno == EINTR);
    return result;
}

/*
 * Opening an otherwise unused primary node can grant DRM master implicitly.
 * In that case drmSetMaster() returns EINVAL even though the fd is already the
 * master, so always ask the kernel for the resulting state.
 */
bool acquireDrmMaster(int fd)
{
    if (drmSetMaster(fd) == 0)
        return true;

    const int setMasterError = errno;
    if (drmIsMaster(fd) == 1)
        return true;

    errno = setMasterError;
    return false;
}

#ifdef DRM_WILDCAT_FEATURE_SCANOUT_LEASE
int scanoutLeaseIoctl(int fd, drm_wildcat_scanout_lease *lease)
{
    return wildcatIoctl(fd, DRM_IOCTL_WILDCAT_SCANOUT_LEASE, lease);
}
#endif

} // namespace

KmsBackend::KmsBackend(Compositor *compositor, QObject *parent)
    : QObject(parent), m_compositor(compositor)
{
    Q_ASSERT(m_compositor);
    m_frameTimer = new QTimer(this);
    m_frameTimer->setSingleShot(true);
    connect(m_frameTimer, &QTimer::timeout, this, [this] {
        if (!m_frameScheduled)
            return;
        if (m_idleFrameSource) {
            wl_event_source_remove(m_idleFrameSource);
            m_idleFrameSource = nullptr;
        }
        renderFrame();
    });
    const int timing = qEnvironmentVariableIntValue("BQS_PRESENT_TIMING");
    m_tracePresentation = timing != 0;
    m_traceSlowFrames = timing == 2;
}

KmsBackend::~KmsBackend()
{
    m_running = false;
    if (m_session)
        disconnect(m_session, nullptr, this, nullptr);
    m_frameTimer->stop();
    if (m_idleFrameSource) {
        wl_event_source_remove(m_idleFrameSource);
        m_idleFrameSource = nullptr;
    }
    delete m_desktop;
    m_desktop = nullptr;
    /*
     * Input first, while the seat session it opened its devices through still
     * exists: libinput closes every device from libinput_unref, through
     * close_restricted, into SeatSession::closeDevice.  Both are children of
     * this object, and ~QObject deletes children in creation order -- the
     * session first -- so leaving it to Qt sent those calls into a freed
     * session and B.QS crashed on every clean exit.
     */
    delete m_seat;
    m_seat = nullptr;

    revokeDirect(nullptr);
    m_compositor->setDirectPresenter({});
    m_compositor->setDirectPresentationRevoker({});

    if (m_display != EGL_NO_DISPLAY) {
        if (m_context != EGL_NO_CONTEXT && m_surface != EGL_NO_SURFACE) {
            eglMakeCurrent(m_display, m_surface, m_surface, m_context);
            m_renderer.releaseResources();
        }
        eglMakeCurrent(m_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (m_context != EGL_NO_CONTEXT)
            eglDestroyContext(m_display, m_context);
        if (m_surface != EGL_NO_SURFACE)
            eglDestroySurface(m_display, m_surface);
        eglTerminate(m_display);
    }
    if (m_gbmSurface)
        gbm_surface_destroy(m_gbmSurface);
    if (m_gbm)
        gbm_device_destroy(m_gbm);

    destroyCursor();
    restoreMode();

    if (m_session && m_fd >= 0)
        m_session->closeDevice(m_fd);

    if (m_fd >= 0) {
        if (m_master)
            drmDropMaster(m_fd);
        ::close(m_fd);
    }

    // The seat last, now that nothing holds a device through it.
    delete m_session;
    m_session = nullptr;
}

bool KmsBackend::start(const QString &devicePath, const QSize &requestedMode)
{
    // The compositor grants exclusive fullscreen; the hardware mode behind it
    // is this backend's to set, so hand it the lever rather than the card.
    m_compositor->setOutputModeSetter([this](const QSize &size) {
        return setOutputMode(size) ? QWaylandOutputMode(outputSize(), refreshRate())
                                   : QWaylandOutputMode();
    });
    if (!openDevice(devicePath))
        return false;
    drmVersion *version = drmGetVersion(m_fd);
    const bool wildcat = version && version->name && QByteArray(version->name, version->name_len) == "wildcat";
    drmFreeVersion(version);
    /*
     * The native Wildcat backend drives exactly one output.  With the driver's
     * dual_head=1 the card exposes a CRTC per head (and no native draw
     * submission), which is what the conventional multi-output path is for.
     */
    bool multiHead = false;
    if (wildcat) {
        if (drmModeRes *resources = drmModeGetResources(m_fd)) {
            multiHead = resources->count_crtcs > 1;
            drmModeFreeResources(resources);
        }
        if (multiHead)
            qInfo() << "B.QS: Wildcat with more than one CRTC (dual head); using the multi-output DRM path";
    }
    if (!wildcat || multiHead) {
        m_compositor->setOutputModeSetter({});
        m_desktop = new DrmDesktop(m_compositor, m_fd, m_session, this);
        return m_desktop->start(requestedMode);
    }
    if (!selectMode(requestedMode) || !setMode() || !createGraphics())
        return false;

    if (!m_renderer.initialize())
        return false;

#ifdef DRM_WILDCAT_FEATURE_PRESENT_COPY
    if (!qEnvironmentVariableIsSet("BQS_DIRECT_PRESENT")
        || qEnvironmentVariableIntValue("BQS_DIRECT_PRESENT") == 1) {
        drm_wildcat_get_info info = {};
        info.size = sizeof(info);
        drmVersion *version = drmGetVersion(m_fd);
        const bool wildcat = version && version->name
                && QByteArray(version->name, version->name_len) == "wildcat";
        drmFreeVersion(version);
        if (wildcat && drmIoctl(m_fd, DRM_IOCTL_WILDCAT_GET_INFO, &info) == 0
            && info.abi_major == DRM_WILDCAT_ABI_MAJOR
            && (info.features & DRM_WILDCAT_FEATURE_PRESENT_COPY)) {
            m_compositor->setDirectPresenter([this](const platform::DmabufDescription &description) {
                return presentDirect(description);
            });
#ifdef DRM_WILDCAT_FEATURE_SCANOUT_LEASE
            m_scanoutLeaseSupported =
                    (info.features & DRM_WILDCAT_FEATURE_SCANOUT_LEASE) != 0;
            if (m_scanoutLeaseSupported) {
                m_compositor->setDirectPresentationRevoker(
                        [this](const platform::DmabufDescription *description) {
                            revokeDirect(description);
                        });
            }
#endif
            qInfo() << "B.QS direct presentation available (experimental)";
        } else {
            qInfo() << "B.QS direct presentation unavailable; using GL composition";
        }
    }
#else
    if (!qEnvironmentVariableIsSet("BQS_DIRECT_PRESENT")
        || qEnvironmentVariableIntValue("BQS_DIRECT_PRESENT") == 1)
        qInfo() << "B.QS direct presentation not compiled in; using GL composition";
#endif

    /*
     * EGL_EXT_buffer_age reports two here, and a buffer left with two frames of
     * damage repainted comes back with stale content: an animating window
     * flickers once per frame, and the desktop around it flickers as it is
     * uncovered. Repainting one frame more is clean. On this card the driver's
     * native draw path owns the flip between the scanout images rather than
     * EGL, so what EGL counts is not what is presented - the age it reports is
     * a lower bound on the real rotation, not the rotation.
     */
    m_compositor->setBufferAgeBias(1);
    QList<QWaylandOutputMode> modes;
    for (const auto &mode : m_modes) {
        if (!modes.contains(waylandMode(mode)))
            modes.append(waylandMode(mode));
    }
    m_compositor->addOutput({{m_outputName, waylandMode(m_mode), {}, 96, true, true},
                             QStringLiteral("Wildcat display"), m_physicalSize, modes});
    m_compositor->displayManager()->setApplyHandler([this](const auto &configurations, QString *error) {
        const auto &c = configurations.first();
        for (const auto &mode : m_modes) {
            if (waylandMode(mode) != c.mode)
                continue;
            if (waylandMode(m_mode) != c.mode && !applyMode(mode)) {
                if (error)
                    *error = tr("The driver could not apply this display mode.");
                return false;
            }
            m_desktopMode = mode;
            return true;
        }
        return false;
    });
    m_compositor->initialize();
    QString settingsError;
    if (!m_compositor->displayManager()->restoreSaved(&settingsError))
        qInfo().noquote() << "B.QS uses the default display mode:" << settingsError;

    m_vblankPacing = qEnvironmentVariable("BQS_VBLANK_PACING") != QLatin1String("0");
    if (m_vblankPacing) {
        m_drmNotifier = new QSocketNotifier(m_fd, QSocketNotifier::Read, this);
        connect(m_drmNotifier, &QSocketNotifier::activated, this, &KmsBackend::handleDrmEvents);
        m_vblankWatchdog = new QTimer(this);
        m_vblankWatchdog->setSingleShot(true);
        m_vblankWatchdog->setInterval(50);
        connect(m_vblankWatchdog, &QTimer::timeout, this, &KmsBackend::vblankArrived);
    }

    connect(m_compositor, &Compositor::renderRequested, this, &KmsBackend::scheduleFrame);
    m_running = true;
    scheduleFrame();
    startInput();

    qInfo().noquote() << "B.QS output:" << outputSize().width() << "x" << outputSize().height() << "@"
                      << m_mode.vrefresh << "Hz on connector" << m_connectorId;
    return true;
}

QSize KmsBackend::outputSize() const
{
    return QSize(m_mode.hdisplay, m_mode.vdisplay);
}

int KmsBackend::refreshRate() const
{
    return waylandMode(m_mode).refreshRate();
}

bool KmsBackend::openDevice(const QString &devicePath)
{
    /*
     * Through a session if one will have us. That is what puts the text console
     * into graphics mode with its keyboard detached - otherwise every keystroke
     * also reaches the getty behind B.QS - and what makes switching away from
     * B.QS and back possible at all. Without a session provider B.QS still runs,
     * as root, with the console live underneath it.
     */
    m_session = new platform::SeatSession(this);
    if (m_session->open()) {
        m_fd = m_session->openDevice(devicePath);
        connect(m_session, &platform::SeatSession::activeChanged, this,
                &KmsBackend::handleSessionActive);
    } else {
        qWarning("B.QS has no session; the console keyboard stays live behind it");
        m_session->deleteLater();
        m_session = nullptr;
    }

    if (m_fd < 0)
        m_fd = ::open(devicePath.toLocal8Bit().constData(), O_RDWR | O_CLOEXEC);
    if (m_fd < 0) {
        qCritical().noquote() << "B.QS could not open" << devicePath << strerror(errno);
        return false;
    }

    // A card nobody else holds may already have made this fd master on open.
    m_master = acquireDrmMaster(m_fd);
    if (!m_master) {
        qCritical() << "B.QS could not become DRM master:" << strerror(errno);
        return false;
    }
    return true;
}

bool KmsBackend::selectMode(const QSize &requested)
{
    drmModeRes *resources = drmModeGetResources(m_fd);
    if (!resources) {
        qCritical() << "B.QS found no DRM resources:" << strerror(errno);
        return false;
    }

    bool found = false;
    for (int index = 0; index < resources->count_connectors && !found; ++index) {
        drmModeConnector *connector = drmModeGetConnector(m_fd, resources->connectors[index]);
        if (!connector)
            continue;

        if (connector->connection == DRM_MODE_CONNECTED && connector->count_modes > 0) {
            int chosen = -1;
            for (int candidate = 0; candidate < connector->count_modes; ++candidate) {
                const drmModeModeInfo &mode = connector->modes[candidate];
                if (!requested.isEmpty()) {
                    if (mode.hdisplay == requested.width() && mode.vdisplay == requested.height()) {
                        chosen = candidate;
                        break;
                    }
                } else if (mode.type & DRM_MODE_TYPE_PREFERRED) {
                    chosen = candidate;
                    break;
                }
            }
            // Mode 0 is the connector's own first choice when nothing matched.
            if (chosen < 0 && requested.isEmpty())
                chosen = 0;

            if (chosen >= 0) {
                m_mode = connector->modes[chosen];
                m_desktopMode = m_mode;
                // Keep the whole list: an exclusive-fullscreen client may ask
                // for a different one later, and the connector is not
                // re-enumerated after start().
                m_modes.clear();
                for (int i = 0; i < connector->count_modes; ++i)
                    m_modes.append(connector->modes[i]);
                m_connectorId = connector->connector_id;
                m_outputName = QStringLiteral("%1-%2").arg(QString::fromLatin1(drmModeGetConnectorTypeName(connector->connector_type)))
                                .arg(connector->connector_type_id);
                m_physicalSize = {int(connector->mmWidth), int(connector->mmHeight)};
                found = true;
            } else {
                qCritical().noquote() << "B.QS found no" << requested.width() << "x" << requested.height()
                                      << "mode on connector" << connector->connector_id;
            }
        }
        drmModeFreeConnector(connector);
    }

    if (found && resources->count_crtcs > 0)
        m_crtcId = resources->crtcs[0];
    else if (found)
        found = false;

    drmModeFreeResources(resources);
    if (!found)
        qCritical() << "B.QS found no connected output with a usable mode";
    return found;
}

/*
 * The mode is set through a dumb framebuffer rather than a GBM one: the kernel
 * binds its scanout images from this, and the driver's native draw path then
 * renders straight into them. Nothing is ever drawn into this buffer.
 */
bool KmsBackend::createScanoutFb()
{
    struct drm_mode_create_dumb create = {};
    create.width = m_mode.hdisplay;
    create.height = m_mode.vdisplay;
    create.bpp = 32;
    if (drmIoctl(m_fd, DRM_IOCTL_MODE_CREATE_DUMB, &create) != 0) {
        qCritical() << "B.QS could not create a scanout buffer:" << strerror(errno);
        return false;
    }
    m_dumbHandle = create.handle;

    if (drmModeAddFB(m_fd, m_mode.hdisplay, m_mode.vdisplay, 24, 32, create.pitch, m_dumbHandle, &m_fbId)
        != 0) {
        qCritical() << "B.QS could not add a framebuffer:" << strerror(errno);
        return false;
    }
    return true;
}

void KmsBackend::destroyScanoutFb()
{
    if (m_fbId != 0) {
        drmModeRmFB(m_fd, m_fbId);
        m_fbId = 0;
    }
    if (m_dumbHandle != 0) {
        struct drm_mode_destroy_dumb destroy = {};
        destroy.handle = m_dumbHandle;
        drmIoctl(m_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);
        m_dumbHandle = 0;
    }
}

bool KmsBackend::setMode()
{
    m_savedCrtc = drmModeGetCrtc(m_fd, m_crtcId);

    if (!createScanoutFb())
        return false;
    if (drmModeSetCrtc(m_fd, m_crtcId, m_fbId, 0, 0, &m_connectorId, 1, &m_mode) != 0) {
        qCritical() << "B.QS could not set the mode:" << strerror(errno);
        return false;
    }
    return true;
}

QList<QSize> KmsBackend::availableModes() const
{
    QList<QSize> sizes;

    for (const drmModeModeInfo &mode : m_modes) {
        const QSize size(mode.hdisplay, mode.vdisplay);

        // The connector lists a mode once per refresh rate; the caller is
        // choosing a resolution, and the refresh is ours to pick.
        if (!sizes.contains(size))
            sizes.append(size);
    }
    std::sort(sizes.begin(), sizes.end(), [](const QSize &a, const QSize &b) {
        return qint64(a.width()) * a.height() > qint64(b.width()) * b.height();
    });
    return sizes;
}

bool KmsBackend::setOutputMode(const QSize &size)
{
    const bool desktop = size.isEmpty();
    const drmModeModeInfo *wanted = nullptr;

    if (desktop) {
        wanted = &m_desktopMode;
    } else {
        // Highest refresh first among equals: the connector lists them in
        // descending order, so the first match is the fastest.
        for (const drmModeModeInfo &mode : m_modes) {
            if (mode.hdisplay == size.width() && mode.vdisplay == size.height()) {
                wanted = &mode;
                break;
            }
        }
    }
    if (!wanted) {
        qInfo() << "B.QS has no" << size << "mode on this connector; keeping"
                << QSize(m_mode.hdisplay, m_mode.vdisplay);
        return false;
    }
    if (wanted->hdisplay == m_mode.hdisplay && wanted->vdisplay == m_mode.vdisplay
        && wanted->vrefresh == m_mode.vrefresh)
        return true;

    return applyMode(*wanted);
}

/*
 * A live mode change, with the GL context kept.
 *
 * The context outlives the surface deliberately: it owns every imported client
 * texture and the shell's backing images, and dropping it would throw away the
 * whole desktop's GPU state to change a resolution.  Only the drawing surface
 * is tied to the mode, because the GBM surface is allocated at the mode's size.
 */
bool KmsBackend::applyMode(const drmModeModeInfo &mode)
{
    const drmModeModeInfo previous = m_mode;

    revokeDirect(nullptr);
    destroyDrawSurface();
    destroyScanoutFb();

    m_mode = mode;
    if (!createScanoutFb() ||
        drmModeSetCrtc(m_fd, m_crtcId, m_fbId, 0, 0, &m_connectorId, 1, &m_mode) != 0) {
        qCritical() << "B.QS could not switch to" << QSize(mode.hdisplay, mode.vdisplay)
                    << "-- going back to" << QSize(previous.hdisplay, previous.vdisplay);
        destroyScanoutFb();
        m_mode = previous;
        if (!createScanoutFb() ||
            drmModeSetCrtc(m_fd, m_crtcId, m_fbId, 0, 0, &m_connectorId, 1, &m_mode) != 0) {
            qCritical() << "B.QS could not restore the previous mode either";
            return false;
        }
        createDrawSurface();
        return false;
    }

    if (!createDrawSurface()) {
        qCritical() << "B.QS set the mode but could not draw at it";
        return false;
    }

    // The cursor plane's sprite is per-CRTC state and a modeset drops it.
    m_cursorShape = Qt::CustomCursor;
    qInfo() << "B.QS output mode is now" << QSize(m_mode.hdisplay, m_mode.vdisplay) << "@"
            << m_mode.vrefresh << "Hz";
    return true;
}

bool KmsBackend::createGraphics()
{
    m_gbm = gbm_create_device(m_fd);
    if (!m_gbm) {
        qCritical() << "B.QS could not create a GBM device";
        return false;
    }

    m_display = eglGetPlatformDisplay(EGL_PLATFORM_GBM_KHR, m_gbm, nullptr);
    if (m_display == EGL_NO_DISPLAY) {
        qCritical() << "B.QS could not get an EGL display for the card";
        return false;
    }

    EGLint major = 0;
    EGLint minor = 0;
    if (!eglInitialize(m_display, &major, &minor)) {
        qCritical() << "B.QS could not initialize EGL";
        return false;
    }
    if (!eglBindAPI(EGL_OPENGL_API)) {
        // Desktop OpenGL, not ES: the composition contract is GL 1.3.
        qCritical() << "B.QS could not bind the desktop OpenGL API";
        return false;
    }

    /*
     * Window surfaces only. The configs this driver publishes support nothing
     * else, which is also why Qt's own eglfs platform cannot start here - it
     * asks for a pbuffer as well.
     */
    const EGLint configAttribs[] = { EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                                     EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
                                     EGL_RED_SIZE, 8,
                                     EGL_GREEN_SIZE, 8,
                                     EGL_BLUE_SIZE, 8,
                                     EGL_NONE };
    EGLint count = 0;
    if (!eglChooseConfig(m_display, configAttribs, nullptr, 0, &count) || count < 1) {
        qCritical() << "B.QS found no usable EGL config";
        return false;
    }

    QList<EGLConfig> configs(count);
    if (!eglChooseConfig(m_display, configAttribs, configs.data(), count, &count)) {
        qCritical() << "B.QS could not enumerate EGL configs";
        return false;
    }

    m_config = nullptr;
    for (EGLConfig candidate : configs) {
        EGLint visual = 0;
        if (eglGetConfigAttrib(m_display, candidate, EGL_NATIVE_VISUAL_ID, &visual)
            && quint32(visual) == kFormat) {
            m_config = candidate;
            break;
        }
    }
    if (!m_config) {
        qCritical() << "B.QS found no EGL config matching the scanout format";
        return false;
    }

    m_context = eglCreateContext(m_display, m_config, EGL_NO_CONTEXT, nullptr);
    if (m_context == EGL_NO_CONTEXT) {
        qCritical() << "B.QS could not create the OpenGL context";
        return false;
    }
    return createDrawSurface();
}

//! The drawing surface for the CURRENT mode; the context is not touched.
bool KmsBackend::createDrawSurface()
{
    // No GBM_BO_USE_SCANOUT: the driver presents these buffers itself.
    m_gbmSurface = gbm_surface_create(m_gbm, m_mode.hdisplay, m_mode.vdisplay, kFormat,
                                      GBM_BO_USE_RENDERING);
    if (!m_gbmSurface) {
        qCritical() << "B.QS could not create a GBM surface";
        return false;
    }

    m_surface = eglCreatePlatformWindowSurface(m_display, m_config, m_gbmSurface, nullptr);
    if (m_surface == EGL_NO_SURFACE) {
        qCritical() << "B.QS could not create the EGL window surface";
        return false;
    }
    if (!eglMakeCurrent(m_display, m_surface, m_surface, m_context)) {
        qCritical() << "B.QS could not make the OpenGL context current";
        return false;
    }
    return true;
}

void KmsBackend::destroyDrawSurface()
{
    if (m_display == EGL_NO_DISPLAY)
        return;

    // Release the surface before destroying it, keeping the context alive so
    // every texture and buffer object survives the mode change.
    eglMakeCurrent(m_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (m_surface != EGL_NO_SURFACE) {
        eglDestroySurface(m_display, m_surface);
        m_surface = EGL_NO_SURFACE;
    }
    if (m_gbmSurface) {
        gbm_surface_destroy(m_gbmSurface);
        m_gbmSurface = nullptr;
    }
}

void KmsBackend::restoreMode()
{
    if (m_fd < 0)
        return;

    if (m_savedCrtc) {
        drmModeSetCrtc(m_fd, m_savedCrtc->crtc_id, m_savedCrtc->buffer_id, m_savedCrtc->x, m_savedCrtc->y,
                       &m_connectorId, 1, &m_savedCrtc->mode);
        drmModeFreeCrtc(m_savedCrtc);
        m_savedCrtc = nullptr;
    }
    if (m_fbId != 0) {
        drmModeRmFB(m_fd, m_fbId);
        m_fbId = 0;
    }
    if (m_dumbHandle != 0) {
        struct drm_mode_destroy_dumb destroy = {};
        destroy.handle = m_dumbHandle;
        drmIoctl(m_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);
        m_dumbHandle = 0;
    }
}

/*!
 * Read the evdev devices and show a pointer.
 *
 * The pointer is the card's own cursor plane: a 32x32 RAMDAC sprite that costs
 * no framebuffer pixels at all, so moving it neither repaints nor waits for a
 * frame. Input is optional in the sense that the output is still correct
 * without it - B.QS says so and carries on rather than refusing to start.
 */
bool KmsBackend::startInput()
{
    m_seat = new platform::LibinputSeat(m_compositor, m_session, this);
    if (!m_seat->start(m_compositor->displayManager()->desktopGeometry()))
        return false;

    uint64_t width = 0;
    uint64_t height = 0;
    if (drmGetCap(m_fd, DRM_CAP_CURSOR_WIDTH, &width) != 0 || width == 0)
        width = kDefaultCursorSize;
    if (drmGetCap(m_fd, DRM_CAP_CURSOR_HEIGHT, &height) != 0 || height == 0)
        height = kDefaultCursorSize;
    m_cursorSize = QSize(int(width), int(height));

    // B.QS reads the devices itself here, so it also owns the seat's keyboard
    // state; nothing else is going to maintain it.
    m_compositor->setOwnsInput(true);
    connect(m_seat, &platform::LibinputSeat::pointerMoved, this, &KmsBackend::updateCursor);
    connect(m_compositor, &Compositor::cursorShapeChanged, this,
            [this] { updateCursor(m_seat->pointerPosition()); });
    updateCursor(m_seat->pointerPosition());
    return true;
}

/*!
 * The dumb buffer holding one cursor shape, created on first use.
 *
 * One buffer per shape rather than one rewritten in place: the sprite that is
 * live is the one the RAMDAC is reading, and a shape is a few kilobytes.
 */
const KmsBackend::CursorBuffer *KmsBackend::cursorBuffer(Qt::CursorShape shape)
{
    if (const auto it = m_cursorBuffers.constFind(shape); it != m_cursorBuffers.constEnd())
        return &*it;

    const platform::CursorSprite &sprite = platform::cursorSprite(shape);
    if (sprite.image.isNull())
        return nullptr;

    struct drm_mode_create_dumb create = {};
    create.width = quint32(m_cursorSize.width());
    create.height = quint32(m_cursorSize.height());
    create.bpp = 32;
    if (drmIoctl(m_fd, DRM_IOCTL_MODE_CREATE_DUMB, &create) != 0) {
        qWarning("B.QS could not allocate a cursor buffer: %s", std::strerror(errno));
        return nullptr;
    }

    struct drm_mode_map_dumb map = {};
    map.handle = create.handle;
    void *pixels = MAP_FAILED;
    if (drmIoctl(m_fd, DRM_IOCTL_MODE_MAP_DUMB, &map) == 0) {
        pixels = mmap(nullptr, create.size, PROT_READ | PROT_WRITE, MAP_SHARED, m_fd,
                      off_t(map.offset));
    }
    if (pixels == MAP_FAILED) {
        qWarning("B.QS could not map a cursor buffer: %s", std::strerror(errno));
        struct drm_mode_destroy_dumb destroy = {};
        destroy.handle = create.handle;
        drmIoctl(m_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);
        return nullptr;
    }

    /*
     * The sprite is smaller than the plane, so clear first and copy what there
     * is: the rest stays transparent. A row of QImage::Format_ARGB32 is already
     * the host-order 0xAARRGGBB the driver reads, on this big-endian machine as
     * much as on a little-endian one.
     */
    std::memset(pixels, 0, create.size);
    const int rows = qMin(sprite.image.height(), m_cursorSize.height());
    const int bytes = qMin(sprite.image.width(), m_cursorSize.width()) * 4;
    for (int y = 0; y < rows; ++y) {
        std::memcpy(static_cast<uchar *>(pixels) + size_t(y) * create.pitch,
                    sprite.image.constScanLine(y), size_t(bytes));
    }

    CursorBuffer buffer;
    buffer.handle = create.handle;
    buffer.size = create.size;
    buffer.map = pixels;
    return &*m_cursorBuffers.insert(shape, buffer);
}

//! Keep the sprite under the pointer, and in the shape that position calls for.
void KmsBackend::updateCursor(const QPoint &position)
{
    if (m_cursorSize.isEmpty())
        return;

    const Qt::CursorShape shape = m_compositor->cursorShape(position);
    if (shape == Qt::BlankCursor) {
        /*
         * A client that hides the pointer -- which every fullscreen game does,
         * having its own crosshair -- gets the PLANE turned off, not a
         * transparent sprite.  The sprite is composited by the CRTC whether or
         * not any of its pixels are opaque, and there is no cursor theme entry
         * to load for "nothing".
         */
        if (m_cursorShape != Qt::BlankCursor) {
            drmModeSetCursor(m_fd, m_crtcId, 0, 0, 0);
            m_cursorShape = Qt::BlankCursor;
            m_cursorHotspot = QPoint(0, 0);
        }
        return;
    }
    if (shape != m_cursorShape) {
        if (const CursorBuffer *buffer = cursorBuffer(shape)) {
            if (drmModeSetCursor(m_fd, m_crtcId, buffer->handle, quint32(m_cursorSize.width()),
                                 quint32(m_cursorSize.height()))
                == 0) {
                m_cursorShape = shape;
                m_cursorHotspot = platform::cursorSprite(shape).hotspot;
            } else {
                qWarning("B.QS could not set the cursor sprite: %s", std::strerror(errno));
            }
        }
    }

    // The plane is placed by its top left corner, so the hotspot is ours to
    // subtract; the driver clips a sprite that lands partly off the left or top.
    const auto configuration = m_compositor->displayManager()->configurations().first();
    const QPoint pixels = ((position - configuration.position) * configuration.scale());
    drmModeMoveCursor(m_fd, m_crtcId, pixels.x() - m_cursorHotspot.x(), pixels.y() - m_cursorHotspot.y());
}

void KmsBackend::destroyCursor()
{
    if (m_fd < 0)
        return;

    if (m_crtcId != 0 && !m_cursorBuffers.isEmpty())
        drmModeSetCursor(m_fd, m_crtcId, 0, 0, 0);

    for (const CursorBuffer &buffer : std::as_const(m_cursorBuffers)) {
        if (buffer.map)
            munmap(buffer.map, buffer.size);
        struct drm_mode_destroy_dumb destroy = {};
        destroy.handle = buffer.handle;
        drmIoctl(m_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);
    }
    m_cursorBuffers.clear();
}

/*!
 * Give the output up, or take it back.
 *
 * Another session owning the seat has set its own mode and drawn its own
 * pixels, so coming back means taking DRM master again, re-applying the mode
 * and repainting everything; there is nothing left of B.QS's frame to trust.
 */
void KmsBackend::handleSessionActive(bool active)
{
    if (m_seat)
        m_seat->setSuspended(!active);
    if (!active) {
        // The kernel's master-drop callback has already revoked the lease.
        m_running = false;
        m_master = false;
        m_scanoutLeaseActive = false;
        clearDirectBuffers();
        return;
    }

    m_master = acquireDrmMaster(m_fd);
    if (!m_master) {
        m_running = false;
        qWarning("B.QS could not regain DRM master: %s", std::strerror(errno));
        return;
    }

    m_running = true;
    if (drmModeSetCrtc(m_fd, m_crtcId, m_fbId, 0, 0, &m_connectorId, 1, &m_mode) != 0)
        qWarning("B.QS could not take the output back: %s", std::strerror(errno));

    m_cursorShape = Qt::CustomCursor;
    if (m_seat)
        updateCursor(m_seat->pointerPosition());
    m_compositor->requestFullRepaint();
    scheduleFrame();
}

void KmsBackend::scheduleFrame()
{
    if (!m_running || m_frameScheduled)
        return;
    // The last frame is not on the glass yet: a swap now would block.
    if (m_waitingForVblank) {
        m_frameWanted = true;
        return;
    }

    queueFrame(0, m_scanoutLeaseActive);
}

void KmsBackend::queueFrame(int delay, bool waylandIdle)
{
    // Several damage reports in one event-loop pass become one frame.
    m_frameScheduled = true;
    if (waylandIdle) {
        // Consume the committed buffer at the end of Wayland dispatch. Qt
        // flushes clients immediately afterwards, so sync replies, buffer
        // releases and frame callbacks travel together instead of waking the
        // producer before the leased frame has been presented.
        m_idleFrameSource = wl_event_loop_add_idle(
                wl_display_get_event_loop(m_compositor->display()),
                [](void *data) {
                    auto *backend = static_cast<KmsBackend *>(data);
                    // Wayland destroys this source after the callback.
                    backend->m_idleFrameSource = nullptr;
                    backend->renderFrame();
                }, this);
        if (m_idleFrameSource)
            return;
    }
    // Qt dispatches Wayland again in aboutToBlock(), including after Qt-only
    // damage. A timer is needed only outside the lease or if add_idle fails.
    m_frameTimer->start(delay);
}

gbm_bo *KmsBackend::importDirectBuffer(const platform::DmabufDescription &description,
                                      bool *cached)
{
    *cached = false;
    struct stat identity = {};
    const bool cacheable = m_scanoutLeaseActive
            && fstat(description.planes[0].fd, &identity) == 0;
    if (cacheable) {
        for (const DirectBuffer &buffer : m_directBuffers) {
            if (buffer.bo && buffer.device == quint64(identity.st_dev)
                && buffer.inode == quint64(identity.st_ino) && buffer.size == description.size
                && buffer.stride == description.planes[0].stride) {
                *cached = true;
                return buffer.bo;
            }
        }
    }

    // GBM owns the GEM handle together with Mesa's other imports on this fd.
    // Raw PRIME import/GEM_CLOSE can invalidate an existing EGL import.
    gbm_import_fd_data import = {};
    import.fd = description.planes[0].fd;
    import.width = description.size.width();
    import.height = description.size.height();
    import.stride = description.planes[0].stride;
    import.format = description.format;
    gbm_bo *bo = gbm_bo_import(m_gbm, GBM_BO_IMPORT_FD, &import, GBM_BO_USE_RENDERING);
    if (!bo || !cacheable)
        return bo;

    // Pin the dma-buf identity as well as its GBM import. Retaining the fd
    // prevents inode/fd reuse from confusing a later, unrelated wl_buffer.
    const int fd = fcntl(description.planes[0].fd, F_DUPFD_CLOEXEC, 0);
    if (fd < 0)
        return bo;
    DirectBuffer &buffer = m_directBuffers[m_nextDirectBuffer];
    m_nextDirectBuffer = (m_nextDirectBuffer + 1) % m_directBuffers.size();
    if (buffer.bo)
        gbm_bo_destroy(buffer.bo);
    if (buffer.fd >= 0)
        close(buffer.fd);
    buffer = {bo, fd, quint64(identity.st_dev), quint64(identity.st_ino),
              description.size, description.planes[0].stride};
    *cached = true;
    return bo;
}

void KmsBackend::clearDirectBuffers()
{
    for (DirectBuffer &buffer : m_directBuffers) {
        if (buffer.bo)
            gbm_bo_destroy(buffer.bo);
        if (buffer.fd >= 0)
            close(buffer.fd);
        buffer = {};
    }
    m_nextDirectBuffer = 0;
}

DirectPresentationResult KmsBackend::presentDirect(
        const platform::DmabufDescription &description)
{
#ifdef DRM_WILDCAT_FEATURE_PRESENT_COPY
    const bool supported = m_running && m_master && description.size == outputSize()
            && description.format == DRM_FORMAT_XRGB8888 && !description.flags
            && description.planeCount == 1 && !description.planes[0].offset
            && (!description.modifierSet || description.modifier == DRM_FORMAT_MOD_LINEAR
                || description.modifier == DRM_FORMAT_MOD_INVALID);
    if (!supported) {
        if (qEnvironmentVariableIntValue("BQS_DIRECT_TRACE") == 1) {
            static bool reported = false;
            if (!reported) {
                qInfo() << "B.QS direct candidate unsupported by backend: running" << m_running
                        << "master" << m_master << "size" << description.size
                        << "output" << outputSize() << "format"
                        << QString::number(description.format, 16) << "flags" << description.flags
                        << "planes" << description.planeCount << "offset"
                        << (description.planeCount ? description.planes[0].offset : 0)
                        << "modifier set" << description.modifierSet << "modifier"
                        << QString::number(description.modifier, 16);
                reported = true;
            }
        }
        return DirectPresentationResult::Failed;
    }

    bool cached = false;
    gbm_bo *bo = importDirectBuffer(description, &cached);
    if (!bo)
        return DirectPresentationResult::Failed;
    const uint32_t handle = gbm_bo_get_handle(bo).u32;
    QElapsedTimer timer;
    if (m_tracePresentation)
        timer.start();
    int result = -1;
    int error = 0;
#ifdef DRM_WILDCAT_FEATURE_SCANOUT_LEASE
    if (m_scanoutLeaseActive) {
        drm_wildcat_scanout_lease present = {};
        present.size = sizeof(present);
        present.op = DRM_WILDCAT_SCANOUT_LEASE_PRESENT;
        present.src_gem_handle = handle;
        present.width = description.size.width();
        present.height = description.size.height();
        present.format = DRM_WILDCAT_FORMAT_XRGB8888;
        result = scanoutLeaseIoctl(m_fd, &present);
        error = errno;
        if (!result) {
            m_framePresented = true;
            m_frameDirect = true;
        } else if (frameNotReady(error) || error == ESTALE) {
            /*
             * ENODATA (EAGAIN before ABI 1.73) means the producer is still
             * building the next frame.
             * ESTALE means its completed frame belongs to a newer wl_buffer
             * commit than the one Qt has latched so far.  Both are transient:
             * retain the previous scanout, suppress the client's frame
             * callback and poll again after returning to the event loop.
             * drmIoctl() cannot be used here while kernels before ABI 1.73
             * are supported: libdrm retries EAGAIN internally forever.
             */
            result = 0;
            m_framePresented = true;
            m_frameDirect = true;
            m_frameDeferred = true;
        } else {
            if (qEnvironmentVariableIntValue("BQS_DIRECT_TRACE") == 1) {
                qInfo() << "B.QS active direct presentation failed:"
                        << strerror(error) << "handle" << handle
                        << "size" << description.size;
            }
            // Preserve the current image for the GL/TEXCOPY fallback which
            // Compositor::render() continues building after false is returned.
            revokeDirect(&description);
        }
    } else
#endif
    {
        drm_wildcat_present_copy copy = {};
        copy.size = sizeof(copy);
        copy.src_gem_handle = handle;
        copy.width = description.size.width();
        copy.height = description.size.height();

        // Land any pending desktop commands before bypassing its GL draw path.
        glFinish();
        if (m_tracePresentation)
            m_frameFinishNs = timer.nsecsElapsed();
        result = wildcatIoctl(m_fd, DRM_IOCTL_WILDCAT_PRESENT_COPY, &copy);
        error = errno;
        if (result && frameNotReady(error)) {
            /* The wl_buffer commit can reach us just before Mesa's FRAME
             * submission.  Keep the current scanout, withhold the client's
             * next frame callback, and retry this same completed buffer from
             * the event loop.  Falling into GL here consumes the token with
             * TEXCOPY and can lose this race forever. */
            result = 0;
            m_framePresented = true;
            m_frameDirect = true;
            m_frameDeferred = true;
        } else if (!result && m_scanoutLeaseSupported) {
            /* Bootstrap is deliberately completed here, before render()
             * sends the client's next frame callback.  That makes ACQUIRE the
             * exact boundary between the private target and hidden scanout. */
            if (!eglSwapBuffers(m_display, m_surface)) {
                result = -1;
                error = errno;
            } else {
                m_framePresented = true;
#ifdef DRM_WILDCAT_FEATURE_SCANOUT_LEASE
                drm_wildcat_scanout_lease acquire = {};
                acquire.size = sizeof(acquire);
                acquire.op = DRM_WILDCAT_SCANOUT_LEASE_ACQUIRE;
                acquire.src_gem_handle = handle;
                acquire.width = description.size.width();
                acquire.height = description.size.height();
                acquire.format = DRM_WILDCAT_FORMAT_XRGB8888;
                if (scanoutLeaseIoctl(m_fd, &acquire) == 0) {
                    m_scanoutLeaseActive = true;
                    qInfo() << "B.QS direct scanout lease acquired";
                } else {
                    static bool acquireReported = false;
                    if (!acquireReported) {
                        qInfo() << "B.QS scanout lease refused; retaining copied presentation:"
                                << strerror(errno);
                        acquireReported = true;
                    }
                }
#endif
            }
        }
        m_frameDirect = result == 0;
    }
    if (m_tracePresentation)
        m_frameCopyNs = timer.nsecsElapsed() - m_frameFinishNs;
    if (!result && !m_frameDeferred
        && qEnvironmentVariableIntValue("BQS_DIRECT_TRACE") == 1) {
        static unsigned frame = 0;
        ++frame;
        if (frame <= 4 || frame % 120 == 0) {
            QStringList pixels;
            for (unsigned i = 0; i < 9; ++i) {
                uint32_t pixel = 0;
                drm_wildcat_readback read = {};
                read.size = sizeof(read);
                read.x = (i % 3 + 1) * description.size.width() / 4;
                read.y = (i / 3 + 1) * description.size.height() / 4;
                read.width = read.height = 1;
                read.data = reinterpret_cast<uintptr_t>(&pixel);
                read.data_size = sizeof(pixel);
                if (drmIoctl(m_fd, DRM_IOCTL_WILDCAT_READBACK, &read))
                    pixels.append(QString::fromLocal8Bit(strerror(errno)));
                else
                    pixels.append(QString::number(pixel, 16));
            }
            qInfo() << "B.QS direct copy pixels before EGL swap" << frame << pixels;
        }
    }
    if (!cached)
        gbm_bo_destroy(bo);
    if (result) {
        static bool reported = false;
        if (!reported) {
            qInfo() << "B.QS direct copy refused; using GL composition:" << strerror(error);
            reported = true;
        }
    }
    if (result)
        return DirectPresentationResult::Failed;
    return m_frameDeferred ? DirectPresentationResult::Deferred
                           : DirectPresentationResult::Presented;
#else
    Q_UNUSED(description);
    return DirectPresentationResult::Failed;
#endif
}

void KmsBackend::revokeDirect(const platform::DmabufDescription *description)
{
#ifdef DRM_WILDCAT_FEATURE_SCANOUT_LEASE
    if (!m_scanoutLeaseActive || m_fd < 0) {
        clearDirectBuffers();
        return;
    }

    gbm_bo *bo = nullptr;
    drm_wildcat_scanout_lease revoke = {};
    revoke.size = sizeof(revoke);
    revoke.op = DRM_WILDCAT_SCANOUT_LEASE_REVOKE;
    if (description && description->planeCount == 1) {
        gbm_import_fd_data import = {};
        import.fd = description->planes[0].fd;
        import.width = description->size.width();
        import.height = description->size.height();
        import.stride = description->planes[0].stride;
        import.format = description->format;
        bo = gbm_bo_import(m_gbm, GBM_BO_IMPORT_FD, &import, GBM_BO_USE_RENDERING);
        if (bo)
            revoke.src_gem_handle = gbm_bo_get_handle(bo).u32;
    }
    const int result = scanoutLeaseIoctl(m_fd, &revoke);
    const int error = errno;
    if (bo)
        gbm_bo_destroy(bo);
    m_scanoutLeaseActive = false;
    if (result && error != ENOENT)
        qWarning() << "B.QS could not revoke direct scanout lease:" << strerror(error);
#else
    Q_UNUSED(description);
#endif
    clearDirectBuffers();
}

void KmsBackend::renderFrame()
{
    m_frameScheduled = false;
    if (!m_running)
        return;

    QElapsedTimer timer;
    if (m_tracePresentation)
        timer.start();
    m_frameDirect = false;
    m_framePresented = false;
    m_frameDeferred = false;
    m_frameFinishNs = m_frameCopyNs = 0;
    const bool rendered = m_compositor->render(&m_renderer, outputSize(), 1.0, true);
    const qint64 renderNs = m_tracePresentation ? timer.nsecsElapsed() : 0;
    if (!rendered) {
        m_compositor->finishSubsurfaceFrame();
    } else if (m_framePresented || eglSwapBuffers(m_display, m_surface)) {
        m_compositor->finishSubsurfaceFrame();
    } else {
        qWarning() << "B.QS could not present a frame";
    }
    if (m_tracePresentation && rendered) {
        const qint64 totalNs = timer.nsecsElapsed();
        if (m_traceSlowFrames && totalNs > 16'000'000)
            qInfo() << "B.QS slow frame ms: render" << renderNs / 1e6 << "swap"
                    << (totalNs - renderNs) / 1e6 << "total" << totalNs / 1e6;
        if (m_timingSize != outputSize()) {
            m_timingSize = outputSize();
            m_presentationTiming[0] = {};
            m_presentationTiming[1] = {};
        }
        auto &timing = m_presentationTiming[m_frameDirect ? 1 : 0];
        ++timing.frames;
        timing.renderNs += renderNs;
        timing.swapNs += totalNs - renderNs;
        timing.finishNs += m_frameFinishNs;
        timing.copyNs += m_frameCopyNs;
        timing.maximumNs = std::max(timing.maximumNs, totalNs);
        if (timing.frames == 120) {
            const double divisor = timing.frames * 1e6;
            qInfo() << "B.QS presentation timing" << (m_frameDirect ? "direct" : "GL")
                    << m_timingSize << timing.frames << "frames; mean ms: render"
                    << timing.renderNs / divisor << "(finish" << timing.finishNs / divisor
                    << "copy" << timing.copyNs / divisor << ") swap"
                    << timing.swapNs / divisor << "max total ms" << timing.maximumNs / 1e6;
            timing = {};
        }
    }

    if (m_frameDeferred && m_running && !m_frameScheduled) {
        queueFrame(1, false);
    } else if (m_vblankPacing && m_running
               && !(m_frameDirect && m_scanoutLeaseActive)) {
        // A leased producer reaches FRAME only after draining the preceding
        // held flip. The kernel already paces it; an extra compositor vblank
        // event and watchdog are needed only for the composited/copy path.
        armVblank();
    }
}

void KmsBackend::armVblank()
{
    drmVBlank vblank = {};
    vblank.request.type = static_cast<drmVBlankSeqType>(DRM_VBLANK_RELATIVE | DRM_VBLANK_EVENT);
    vblank.request.sequence = 1;
    vblank.request.signal = reinterpret_cast<unsigned long>(this);
    if (drmWaitVBlank(m_fd, &vblank) != 0) {
        qWarning() << "B.QS: no vblank events:" << strerror(errno) << "- frames are no longer paced";
        m_vblankPacing = false;
        return;
    }
    m_waitingForVblank = true;
    m_vblankWatchdog->start();
}

void KmsBackend::handleDrmEvents()
{
    drmEventContext context = {};
    context.version = 2;
    context.vblank_handler = [](int, unsigned int, unsigned int, unsigned int, void *data) {
        static_cast<KmsBackend *>(data)->vblankArrived();
    };
    drmHandleEvent(m_fd, &context);
}

void KmsBackend::vblankArrived()
{
    // The watchdog and the event can race; the first one wins.
    if (!m_waitingForVblank)
        return;
    m_waitingForVblank = false;
    m_vblankWatchdog->stop();
    if (m_frameWanted) {
        m_frameWanted = false;
        scheduleFrame();
    }
}

} // namespace bqs
