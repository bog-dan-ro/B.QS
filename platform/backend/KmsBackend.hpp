#pragma once

#include "renderer/Gl13Renderer.hpp"

#include <QObject>
#include <QSize>
#include <QString>

#include <EGL/egl.h>
#include <xf86drmMode.h>

struct gbm_device;
struct gbm_surface;

namespace bqs {

class Compositor;

/*!
 * The DRM/KMS output backend: B.QS on the bare card, with no X and no host
 * compositor underneath it.
 *
 * It follows the path the Wildcat driver has hardware-proven (see
 * drm-wildcat/tests/eglgbmswap.c): take DRM master, set a mode once through a
 * dumb framebuffer so the kernel binds the scanout, then create a GBM window
 * surface and an OpenGL context on it and present with eglSwapBuffers(). On this
 * hardware the driver's native draw path owns the flip between the scanout
 * images, so there is deliberately no drmModePageFlip() here and no
 * front-buffer locking; a generic KMS backend would do both.
 *
 * The compositor is damage driven, so frames are scheduled rather than looped:
 * an idle desktop presents nothing at all.
 */
class KmsBackend final : public QObject
{
    Q_OBJECT

public:
    explicit KmsBackend(Compositor *compositor, QObject *parent = nullptr);
    ~KmsBackend() override;

    /*!
     * Take the card and bring up the output.
     *
     * \a requestedMode picks a mode by size; an empty size takes the
     * connector's preferred one.
     */
    bool start(const QString &devicePath, const QSize &requestedMode);

    QSize outputSize() const;
    int refreshRate() const;

private:
    bool openDevice(const QString &devicePath);
    bool selectMode(const QSize &requested);
    bool setMode();
    bool createGraphics();
    void restoreMode();
    void scheduleFrame();
    void renderFrame();

    Compositor *m_compositor = nullptr;
    Gl13Renderer m_renderer;

    int m_fd = -1;
    bool m_master = false;
    drmModeCrtc *m_savedCrtc = nullptr;
    drmModeModeInfo m_mode = {};
    quint32 m_connectorId = 0;
    quint32 m_crtcId = 0;
    quint32 m_fbId = 0;
    quint32 m_dumbHandle = 0;

    gbm_device *m_gbm = nullptr;
    gbm_surface *m_gbmSurface = nullptr;
    EGLDisplay m_display = EGL_NO_DISPLAY;
    EGLSurface m_surface = EGL_NO_SURFACE;
    EGLContext m_context = EGL_NO_CONTEXT;

    bool m_frameScheduled = false;
    bool m_running = false;
};

} // namespace bqs
