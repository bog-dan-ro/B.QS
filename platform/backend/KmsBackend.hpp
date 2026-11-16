#pragma once

#include "renderer/Gl13Renderer.hpp"

#include <QHash>
#include <QObject>
#include <QPoint>
#include <QSize>
#include <QString>

#include <array>

class QSocketNotifier;
class QTimer;

#include <EGL/egl.h>
#include <xf86drmMode.h>

struct gbm_device;
struct gbm_surface;
struct gbm_bo;
struct wl_event_source;

namespace bqs {

class Compositor;
class DrmDesktop;
enum class DirectPresentationResult;

namespace platform {
class LibinputSeat;
class SeatSession;
struct DmabufDescription;
}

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

    //! Every mode the connector offers, deduplicated, largest first.
    QList<QSize> availableModes() const;

    /*!
     * Switch the CRTC to a mode of \a size, or back to the desktop mode when
     * \a size is empty.
     *
     * This is a REAL modeset, which is what an exclusive-fullscreen game wants
     * and what scaling a game to the desktop mode is not: on fill-rate-bound
     * hardware, rendering 640x480 into a 640x480 CRTC is a different workload
     * from rendering it into a 1024x768 one.
     *
     * Returns false and changes nothing if no such mode exists, so the caller
     * falls back to composited fullscreen at the current mode.
     */
    bool setOutputMode(const QSize &size);

private:
    //! A cursor image in a dumb buffer, ready for the DRM cursor plane.
    struct CursorBuffer
    {
        quint32 handle = 0;
        quint64 size = 0;
        void *map = nullptr;
    };

    bool openDevice(const QString &devicePath);
    bool selectMode(const QSize &requested);
    bool setMode();
    bool createScanoutFb();
    void destroyScanoutFb();
    bool applyMode(const drmModeModeInfo &mode);
    bool createGraphics();
    bool createDrawSurface();
    void destroyDrawSurface();
    bool startInput();
    void handleSessionActive(bool active);
    const CursorBuffer *cursorBuffer(Qt::CursorShape shape);
    void updateCursor(const QPoint &position);
    void destroyCursor();
    void restoreMode();
    void scheduleFrame();
    void queueFrame(int delay, bool waylandIdle);
    void renderFrame();
    void armVblank();
    void handleDrmEvents();
    void vblankArrived();
    DirectPresentationResult presentDirect(const platform::DmabufDescription &description);
    void revokeDirect(const platform::DmabufDescription *description);
    gbm_bo *importDirectBuffer(const platform::DmabufDescription &description, bool *cached);
    void clearDirectBuffers();

    Compositor *m_compositor = nullptr;
    DrmDesktop *m_desktop = nullptr;
    QString m_outputName;
    QSize m_physicalSize;
    Gl13Renderer m_renderer;

    int m_fd = -1;
    bool m_master = false;
    drmModeCrtc *m_savedCrtc = nullptr;
    drmModeModeInfo m_mode = {};
    //! Every mode the connector offers, and the one the desktop runs at.
    QList<drmModeModeInfo> m_modes;
    drmModeModeInfo m_desktopMode = {};
    quint32 m_connectorId = 0;
    quint32 m_crtcId = 0;
    quint32 m_fbId = 0;
    quint32 m_dumbHandle = 0;

    gbm_device *m_gbm = nullptr;
    gbm_surface *m_gbmSurface = nullptr;
    EGLDisplay m_display = EGL_NO_DISPLAY;
    EGLConfig m_config = nullptr;
    EGLSurface m_surface = EGL_NO_SURFACE;
    EGLContext m_context = EGL_NO_CONTEXT;

    platform::SeatSession *m_session = nullptr;
    platform::LibinputSeat *m_seat = nullptr;
    QHash<int, CursorBuffer> m_cursorBuffers;
    QSize m_cursorSize;
    QPoint m_cursorHotspot;
    Qt::CursorShape m_cursorShape = Qt::CustomCursor;

    bool m_frameScheduled = false;
    QTimer *m_frameTimer = nullptr;
    wl_event_source *m_idleFrameSource = nullptr;
    bool m_running = false;

    /*
     * Frame pacing.  A presented frame is held by the kernel until the next
     * vertical blank, and a second swap before then blocks this thread in the
     * ioctl -- and libinput with it, since it shares the thread.  So after
     * each presented frame the next one waits for the vblank event, and
     * damage that arrives meanwhile only marks a frame wanted.  The watchdog
     * keeps a missing event (display off, session switched away) from
     * freezing the desktop.  BQS_VBLANK_PACING=0 turns it off.
     */
    QSocketNotifier *m_drmNotifier = nullptr;
    QTimer *m_vblankWatchdog = nullptr;
    bool m_vblankPacing = false;
    bool m_waitingForVblank = false;
    bool m_frameWanted = false;

    // Opt-in wall-clock diagnostics; no extra GPU synchronization.
    struct PresentationTiming
    {
        unsigned frames = 0;
        qint64 renderNs = 0;
        qint64 swapNs = 0;
        qint64 finishNs = 0;
        qint64 copyNs = 0;
        qint64 maximumNs = 0;
    };
    bool m_tracePresentation = false;
    bool m_traceSlowFrames = false;
    bool m_frameDirect = false;
    bool m_framePresented = false;
    bool m_frameDeferred = false;
    bool m_scanoutLeaseSupported = false;
    bool m_scanoutLeaseActive = false;
    struct DirectBuffer
    {
        gbm_bo *bo = nullptr;
        int fd = -1;
        quint64 device = 0;
        quint64 inode = 0;
        QSize size;
        quint32 stride = 0;
    };
    std::array<DirectBuffer, 4> m_directBuffers;
    unsigned m_nextDirectBuffer = 0;
    qint64 m_frameFinishNs = 0;
    qint64 m_frameCopyNs = 0;
    QSize m_timingSize;
    PresentationTiming m_presentationTiming[2];
};

} // namespace bqs
