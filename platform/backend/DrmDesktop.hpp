#pragma once

#include "platform/DisplayManager.hpp"
#include <QObject>
#include <memory>
#include <vector>
#include <EGL/egl.h>

class QSocketNotifier;
struct gbm_device;

namespace bqs {
class Compositor;
namespace platform { class SeatSession; class LibinputSeat; }

//! Conventional GBM front-buffer scanout, with one swap chain per connector.
//! The Wildcat native-swap path remains in KmsBackend.
class DrmDesktop final : public QObject
{
    Q_OBJECT
public:
    DrmDesktop(Compositor *compositor, int fd, platform::SeatSession *session, QObject *parent);
    ~DrmDesktop() override;
    bool start(const QSize &requestedMode);

private:
    struct Head;
    bool createSurface(Head &head, const QWaylandOutputMode &mode, QString *error);
    void destroySurface(Head &head);
    bool apply(const platform::DisplayManager::Configurations &configurations, QString *error);
    void scheduleFrame();
    void renderFrames();
    void handleEvents();
    void flipComplete(Head &head);
    void updateCursor();
    bool drainFlips();

    Compositor *m_compositor;
    int m_fd;
    platform::SeatSession *m_session;
    platform::LibinputSeat *m_seat = nullptr;
    gbm_device *m_gbm = nullptr;
    EGLDisplay m_display = EGL_NO_DISPLAY;
    EGLConfig m_config = nullptr;
    std::vector<std::unique_ptr<Head>> m_heads;
    QSocketNotifier *m_notifier = nullptr;
    bool m_validating = false;
    bool m_active = true;
    bool m_scheduled = false;
};

} // namespace bqs
