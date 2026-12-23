#pragma once

#include "decorations/BeDecoration.hpp"
#include "platform/DisplayManager.hpp"

#include <QHash>
#include <QImage>
#include <QPointer>
#include <QRegion>
#include <QSet>
#include <QWaylandCompositor>
#include <QWaylandOutputMode>

#include <functional>

#include <memory>

class QWaylandOutput;
class QWaylandSeat;
class QWaylandXdgDecorationManagerV1;
class QWaylandXdgOutputV1;
class QWaylandXdgOutputManagerV1;
class QWaylandXdgPopup;
class QWaylandXdgShell;
class QWaylandXdgSurface;
class QWaylandXdgToplevel;
class QWindow;
class QKeyEvent;
struct wl_protocol_logger;

namespace bqs {

class Gl13Renderer;
class FractionalScaleManager;
class LinuxDmabuf;
class PointerConstraints;
class PrimarySelection;
class DataDevice;
class Drag;
class SeatKeyboard;
class SurfaceView;
class XWaylandManager;
class XdgToplevelDragManager;

namespace platform {
class XWaylandServer;
struct DmabufDescription;
}

namespace shell {
class Shell;
}

namespace wm {
class WindowManager;
}

//! Result of asking an output backend to bypass GL composition for one frame.
enum class DirectPresentationResult
{
    Failed,
    Presented,
    Deferred,
};

/*!
 * The B.QS Wayland server.
 *
 * It owns the protocol objects, routes input between the window manager and the
 * clients, and walks the window stack once per frame to feed the renderer.
 */
class Compositor final : public QWaylandCompositor
{
    Q_OBJECT

public:
    /*!
     * Start the helpers a desktop session needs: the polkit authentication agent. Called by the
     * program once the outputs exist, and not by the constructor, so that tests do not start them.
     */
    void startSessionServices();
    explicit Compositor(QObject *parent = nullptr);
    ~Compositor() override;

    void setWindow(QWindow *window);
    /*!
     * Describe the output when there is no window to take it from.
     *
     * The DRM/KMS backend owns a real mode, so it states one; the nested
     * backend lets the output follow its window instead.
     */
    void setOutputSize(const QSize &size, int refreshRate);

    /*!
     * Install the backend's real modeset.
     *
     * It is given the size a client wants, or an empty size for the desktop
     * mode, and returns the mode actually achieved -- invalid when the connector
     * has no such mode, which is the caller's signal to fall back to
     * composited fullscreen at the current one.
     */
    void setOutputModeSetter(std::function<QWaylandOutputMode(const QSize &)> setter);
    /*!
     * Optional direct presentation.
     *
     * A deferred frame stays on the direct path but receives neither a client
     * frame callback nor a GL fallback; the backend retries it once its producer
     * has reached the presentation boundary.
     */
    void setDirectPresenter(
            std::function<DirectPresentationResult(const platform::DmabufDescription &)> presenter);
    //! Tear down a direct lease before the first GL fallback frame is drawn.
    void setDirectPresentationRevoker(
            std::function<void(const platform::DmabufDescription *)> revoker);
    //! Ask the backend for a mode and, if it lands, republish the output at it.
    bool requestOutputMode(const QSize &size);
    void initialize();

    platform::DisplayManager *displayManager() const { return m_displayManager; }
    DataDevice *dataDevice() const { return m_dataDevice.get(); }
    void addOutput(const platform::Display &display, QWindow *window = nullptr);
    void removeOutput(const QString &id);
    void renderOutput(Gl13Renderer *renderer, const QString &id);
    void finishSubsurfaceFrame(const QString &id = {});

    bool render(Gl13Renderer *renderer, const QSize &logicalSize, qreal devicePixelRatio,
                bool allowIdleSkip = false);

    void handleMousePress(const QPoint &position, Qt::MouseButton button);
    void handleMouseRelease(const QPoint &position, Qt::MouseButton button, Qt::MouseButtons buttons);
    void handleMouseMove(const QPoint &position);
    //! Send unclipped motion to relative-pointer clients; true while locked.
    bool handleRelativeMouseMove(const QPointF &delta, const QPointF &unaccelerated,
                                 quint64 timeUsec);
    void handleMouseWheel(const QPoint &angleDelta);
    void handleKeyPress(QKeyEvent *event);
    void handleKeyRelease(QKeyEvent *event);
    /*!
     * State that B.QS reads the input devices itself.
     *
     * Qt keeps the seat's keyboard state - the pressed-key list, the keymap and
     * the modifiers - in a window system event handler, so it only runs for keys
     * that arrive through a platform plugin. On a real output there is no
     * platform plugin delivering anything, and without that bookkeeping a client
     * is never told that Shift is down: it receives the key and maps it bare.
     */
    void setOwnsInput(bool ownsInput);
    void clearPointerFocus();

    Qt::CursorShape cursorShape(const QPoint &position) const;
    //! The next frame repaints the whole output, after a resize or an expose.
    void requestFullRepaint();
    /*!
     * Save the next composited frame of every display, as one PNG in the
     * user's Pictures folder. Print Screen asks for this.
     */
    void requestScreenshot();
    //! Repaint all of each requested frame when the backend cannot preserve it.
    void setFullRepaint(bool enabled);
    /*!
     * Repaint \a bias frames of damage more than the buffer age asks for.
     *
     * A backend states this when it knows the presentation path rotates through
     * more buffers than EGL_EXT_buffer_age accounts for, which is not something
     * the extension can be asked about.
     */
    void setBufferAgeBias(int bias);

Q_SIGNALS:
    void renderRequested();
    //! The hardware/host cursor shape changed; framebuffer pixels did not.
    void cursorShapeChanged();
    void quitRequested();
    //! \a path is empty when the screenshot could not be written.
    void screenshotSaved(const QString &path);

protected:
    QWaylandSeat *createSeat() override;
    QWaylandKeyboard *createKeyboardDevice(QWaylandSeat *seat) override;

private:
    void enableAcceleratedClients();
    void startXWayland();
    void handleToplevelCreated(QWaylandXdgToplevel *toplevel, QWaylandXdgSurface *xdgSurface);
    void handlePopupCreated(QWaylandXdgPopup *popup, QWaylandXdgSurface *xdgSurface);
    void forwardPointerMove(const QPoint &position);
    void finishPointerGrab(const QPoint &position, Qt::MouseButton button, Qt::MouseButtons buttons);
    bool mayDrag(const Drag *drag) const;
    void startDrag(Drag *drag);
    void moveDrag(const QPoint &position);
    void dropDrag();
    void updateDragModifiers(const QKeyEvent *event, bool pressed);
    void startX11Drag(Drag *drag);
    void moveX11Drag(const QPoint &position);
    SeatKeyboard *seatKeyboard() const;
    void updateKeyboardState(QKeyEvent *event, bool pressed);
    void consumeKeyPress(const QKeyEvent *event);
    std::unique_ptr<QKeyEvent> translateKey(const QKeyEvent *event, bool pressed) const;
    void syncOutputs();
    bool renderFrame(Gl13Renderer *renderer, const QString &id, bool allowIdleSkip = false);
    void captureScreenshot(Gl13Renderer *renderer, const QString &id);
    qreal surfaceScale(QWaylandSurface *surface) const;

    struct OutputState
    {
        QPointer<QWindow> window;
        QWaylandOutput *output = nullptr;
        QWaylandXdgOutputV1 *xdgOutput = nullptr;
        QRegion pendingDamage;
        QList<QPointer<QWaylandSurface>> presentedSubsurfaces;
        QList<QRegion> damageHistory;
        QRect lastGeometry;
        int fullRepaintFrames = 4;
    };
    struct SubsurfacePlacement
    {
        QRect rect;
        QRect visible;
        QRectF sample;
        QRegion opaqueRegion;
        qsizetype order;
        bool aboveRoot;
        bool opaque;
    };
    QHash<quint64, SubsurfacePlacement> m_subsurfacePlacements;
    QHash<QString, OutputState> m_outputs;
    platform::DisplayManager *m_displayManager = nullptr;
    QWaylandXdgOutputManagerV1 *m_xdgOutputManager = nullptr;
    std::unique_ptr<FractionalScaleManager> m_fractionalScale;

    QPointer<QWindow> m_window;
    QSize m_configuredOutputSize;
    int m_configuredRefreshRate = 60000;
    QWaylandOutput *m_output = nullptr;
    QWaylandXdgOutputV1 *m_xdgOutput = nullptr;
    QWaylandXdgShell *m_xdgShell = nullptr;
    QWaylandXdgDecorationManagerV1 *m_xdgDecoration = nullptr;
    LinuxDmabuf *m_linuxDmabuf = nullptr;
    std::unique_ptr<PointerConstraints> m_pointerConstraints;
    std::unique_ptr<DataDevice> m_dataDevice;
    std::unique_ptr<PrimarySelection> m_primarySelection;
    XdgToplevelDragManager *m_xdgToplevelDragManager = nullptr;
    //! What the pointer drags at the moment.
    QPointer<Drag> m_drag;
    //! The same, but of an X11 client, which has the pointer all the while.
    QPointer<Drag> m_x11Drag;
    //! That, once the button is released, until the client says whether it drops it.
    QPointer<Drag> m_x11Drop;
    //! The button that holds it, or m_pointerGrab.
    Qt::MouseButton m_grabButton = Qt::NoButton;
    //! The window that goes with a drag, a tab torn off for example.
    QPointer<QWaylandXdgToplevel> m_dragToplevel;
    QPoint m_dragOffset;
    QPoint m_pointerPosition;
    platform::XWaylandServer *m_xwaylandServer = nullptr;
    XWaylandManager *m_xwaylandManager = nullptr;
    wl_protocol_logger *m_protocolLogger = nullptr;
    std::unique_ptr<deco::Decoration> m_decoration;
    wm::WindowManager *m_windowManager = nullptr;
    shell::Shell *m_shell = nullptr;
    QPointer<SurfaceView> m_pointerGrab;
    quint64 m_frameCount = 0;
    QSet<quint32> m_shellKeys;
    bool m_forceFullRepaint = false;
    std::function<QWaylandOutputMode(const QSize &)> m_outputModeSetter;
    std::function<DirectPresentationResult(const platform::DmabufDescription &)> m_directPresenter;
    std::function<void(const platform::DmabufDescription *)> m_directPresentationRevoker;
    QPointer<SurfaceView> m_directPresentationView;
    bool m_directPresentationActive = false;
    bool m_exclusiveAnnounced = false;
    //! The client with the pointer asked for a null cursor surface.
    bool m_clientHidCursor = false;
    bool m_exclusiveRefused = false;
    bool m_debugDamage = false;
    int m_bufferAgeBias = 0;
    bool m_ownsInput = false;
    bool m_screenshotPending = false;
    QHash<QString, QImage> m_screenshotParts;
    bool m_pointerConsumed = false;
    bool m_initialized = false;
};

} // namespace bqs
