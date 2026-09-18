#include "platform/backend/KmsBackend.hpp"

#include "compositor/Compositor.hpp"

#include <QDebug>
#include <QTimer>

#include <EGL/eglext.h>
#include <gbm.h>
#include <xf86drm.h>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

namespace bqs {
namespace {

//! The one format the Wildcat scanout planes take, and the only one B.QS needs.
constexpr uint32_t kFormat = GBM_FORMAT_XRGB8888;

} // namespace

KmsBackend::KmsBackend(Compositor *compositor, QObject *parent)
    : QObject(parent), m_compositor(compositor)
{
    Q_ASSERT(m_compositor);
}

KmsBackend::~KmsBackend()
{
    m_running = false;

    if (m_display != EGL_NO_DISPLAY) {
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

    restoreMode();

    if (m_fd >= 0) {
        if (m_master)
            drmDropMaster(m_fd);
        ::close(m_fd);
    }
}

bool KmsBackend::start(const QString &devicePath, const QSize &requestedMode)
{
    if (!openDevice(devicePath) || !selectMode(requestedMode) || !setMode() || !createGraphics())
        return false;

    if (!m_renderer.initialize())
        return false;

    m_compositor->setOutputSize(outputSize(), refreshRate());
    m_compositor->initialize();

    connect(m_compositor, &Compositor::renderRequested, this, &KmsBackend::scheduleFrame);
    m_running = true;
    scheduleFrame();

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
    // Wayland reports millihertz.
    return m_mode.vrefresh * 1000;
}

bool KmsBackend::openDevice(const QString &devicePath)
{
    m_fd = ::open(devicePath.toLocal8Bit().constData(), O_RDWR | O_CLOEXEC);
    if (m_fd < 0) {
        qCritical().noquote() << "B.QS could not open" << devicePath << strerror(errno);
        return false;
    }

    // A card nobody else holds gives master implicitly; an error only matters
    // if something else is still in charge of the display.
    if (drmSetMaster(m_fd) == 0) {
        m_master = true;
    } else if (errno != EINVAL && errno != EACCES) {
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
                m_connectorId = connector->connector_id;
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

bool KmsBackend::setMode()
{
    m_savedCrtc = drmModeGetCrtc(m_fd, m_crtcId);

    /*
     * The mode is set through a dumb framebuffer rather than a GBM one: the
     * kernel binds its scanout images from this, and the driver's native draw
     * path then renders straight into them. Nothing is ever drawn into this
     * buffer.
     */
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
    if (drmModeSetCrtc(m_fd, m_crtcId, m_fbId, 0, 0, &m_connectorId, 1, &m_mode) != 0) {
        qCritical() << "B.QS could not set the mode:" << strerror(errno);
        return false;
    }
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

    EGLConfig config = nullptr;
    for (EGLConfig candidate : configs) {
        EGLint visual = 0;
        if (eglGetConfigAttrib(m_display, candidate, EGL_NATIVE_VISUAL_ID, &visual)
            && quint32(visual) == kFormat) {
            config = candidate;
            break;
        }
    }
    if (!config) {
        qCritical() << "B.QS found no EGL config matching the scanout format";
        return false;
    }

    // No GBM_BO_USE_SCANOUT: the driver presents these buffers itself.
    m_gbmSurface = gbm_surface_create(m_gbm, m_mode.hdisplay, m_mode.vdisplay, kFormat,
                                      GBM_BO_USE_RENDERING);
    if (!m_gbmSurface) {
        qCritical() << "B.QS could not create a GBM surface";
        return false;
    }

    m_surface = eglCreatePlatformWindowSurface(m_display, config, m_gbmSurface, nullptr);
    if (m_surface == EGL_NO_SURFACE) {
        qCritical() << "B.QS could not create the EGL window surface";
        return false;
    }

    m_context = eglCreateContext(m_display, config, EGL_NO_CONTEXT, nullptr);
    if (m_context == EGL_NO_CONTEXT) {
        qCritical() << "B.QS could not create the OpenGL context";
        return false;
    }
    if (!eglMakeCurrent(m_display, m_surface, m_surface, m_context)) {
        qCritical() << "B.QS could not make the OpenGL context current";
        return false;
    }
    return true;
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

void KmsBackend::scheduleFrame()
{
    if (!m_running || m_frameScheduled)
        return;

    // Several damage reports in one event-loop pass become one frame.
    m_frameScheduled = true;
    QTimer::singleShot(0, this, &KmsBackend::renderFrame);
}

void KmsBackend::renderFrame()
{
    m_frameScheduled = false;
    if (!m_running)
        return;

    m_compositor->render(&m_renderer, outputSize(), 1.0);
    if (!eglSwapBuffers(m_display, m_surface))
        qWarning() << "B.QS could not present a frame";
}

} // namespace bqs
