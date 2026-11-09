#include "platform/input/LibinputSeat.hpp"

#include "compositor/Compositor.hpp"
#include "platform/SeatSession.hpp"

#include <QDebug>
#include <QKeyEvent>
#include <QSocketNotifier>

#include <libinput.h>
#include <libudev.h>
#include <linux/input-event-codes.h>

#include <cerrno>
#include <ctime>
#include <fcntl.h>
#include <unistd.h>

namespace bqs::platform {
namespace {

/*!
 * Open a device for libinput, through the session when there is one.
 *
 * A session provider hands out the device and can take it back when another
 * session gets the seat; opening it directly works only as root and keeps
 * working after a switch away, which is exactly what it must not do.
 */
int openRestricted(const char *path, int flags, void *userData)
{
    if (auto *session = static_cast<SeatSession *>(userData)) {
        const int fd = session->openDevice(QString::fromLocal8Bit(path));
        if (fd >= 0)
            return fd;
    }

    const int fd = ::open(path, flags | O_CLOEXEC);
    return fd < 0 ? -errno : fd;
}

void closeRestricted(int fd, void *userData)
{
    if (auto *session = static_cast<SeatSession *>(userData))
        session->closeDevice(fd);
    ::close(fd);
}

constexpr libinput_interface kInterface = { openRestricted, closeRestricted };

Qt::MouseButton mouseButton(quint32 code)
{
    switch (code) {
    case BTN_LEFT:
        return Qt::LeftButton;
    case BTN_RIGHT:
        return Qt::RightButton;
    case BTN_MIDDLE:
        return Qt::MiddleButton;
    default:
        return Qt::NoButton;
    }
}

/*!
 * The Qt key for the codes the shell navigates with.
 *
 * Everything else stays Qt::Key_unknown: the shell will not claim it, and the
 * compositor forwards the scan code to the focused client, which runs its own
 * keymap. Translating the whole keyboard here would duplicate the xkb state the
 * Wayland seat already keeps.
 */
int shellKey(quint32 code)
{
    if (code >= KEY_1 && code <= KEY_9)
        return Qt::Key_1 + int(code - KEY_1);
    switch (code) {
    case KEY_0:
        return Qt::Key_0;
    case KEY_MINUS:
        return Qt::Key_Minus;
    case KEY_TAB:
        return Qt::Key_Tab;
    case KEY_BACKSPACE:
        return Qt::Key_Backspace;
    case KEY_DELETE:
        return Qt::Key_Delete;
    case KEY_HOME:
        return Qt::Key_Home;
    case KEY_END:
        return Qt::Key_End;
    case KEY_ESC:
        return Qt::Key_Escape;
    case KEY_ENTER:
    case KEY_KPENTER:
        return Qt::Key_Return;
    case KEY_SPACE:
        return Qt::Key_Space;
    case KEY_UP:
        return Qt::Key_Up;
    case KEY_DOWN:
        return Qt::Key_Down;
    case KEY_LEFT:
        return Qt::Key_Left;
    case KEY_RIGHT:
        return Qt::Key_Right;
    default:
        return Qt::Key_unknown;
    }
}

} // namespace

LibinputSeat::LibinputSeat(Compositor *compositor, SeatSession *session, QObject *parent)
    : QObject(parent), m_compositor(compositor), m_session(session),
      m_debug(!qEnvironmentVariableIsEmpty("BQS_INPUT_DEBUG"))
{
    Q_ASSERT(m_compositor);
}

LibinputSeat::~LibinputSeat()
{
    if (m_libinput)
        libinput_unref(m_libinput);
    if (m_udev)
        udev_unref(m_udev);
}

bool LibinputSeat::start(const QRect &outputGeometry)
{
    m_bounds = outputGeometry;
    connect(m_compositor->displayManager(), &DisplayManager::changed, this, [this] {
        m_bounds = m_compositor->displayManager()->desktopGeometry();
        movePointerTo(m_compositor->displayManager()->constrainPointer(m_pointer.toPoint()));
    });
    m_pointer = QPointF(m_bounds.center());

    m_udev = udev_new();
    if (!m_udev) {
        qWarning("B.QS could not create a udev context; there will be no input");
        return false;
    }

    m_libinput = libinput_udev_create_context(&kInterface, m_session, m_udev);
    if (!m_libinput) {
        qWarning("B.QS could not create a libinput context; there will be no input");
        return false;
    }
    if (libinput_udev_assign_seat(m_libinput, "seat0") != 0) {
        qWarning("B.QS could not assign libinput to seat0; there will be no input");
        return false;
    }

    auto *notifier = new QSocketNotifier(libinput_get_fd(m_libinput), QSocketNotifier::Read, this);
    connect(notifier, &QSocketNotifier::activated, this, &LibinputSeat::dispatch);

    // The devices found while assigning the seat are already queued as events.
    dispatch();
    return true;
}

QPoint LibinputSeat::pointerPosition() const
{
    return m_pointer.toPoint();
}

/*!
 * Stop reading the devices, or start again.
 *
 * libinput drops the device state while suspended, so on resume it re-reads
 * every device and reports what changed; nothing stays held from before the
 * switch.
 */
void LibinputSeat::setSuspended(bool suspended)
{
    if (!m_libinput)
        return;

    if (suspended) {
        libinput_suspend(m_libinput);
    } else if (libinput_resume(m_libinput) != 0) {
        qWarning("B.QS could not take its input devices back");
    }
}

void LibinputSeat::dispatch()
{
    if (libinput_dispatch(m_libinput) != 0)
        return;

    /*
     * A batch of queued events becomes one pointer position.
     *
     * Where the pointer ends up is all a motion event carries, so delivering
     * each one separately buys nothing and costs a hit test, a Wayland motion
     * event and an ioctl apiece - which is how a slow machine falls further and
     * further behind its own mouse. Anything that is not motion flushes what has
     * accumulated first, because a click has to land where the pointer was when
     * the button went down.
     */
    while (libinput_event *event = libinput_get_event(m_libinput)) {
        handleEvent(event);
        libinput_event_destroy(event);
    }
    flushMotion();
}

void LibinputSeat::handleEvent(libinput_event *event)
{
    switch (libinput_event_get_type(event)) {
    case LIBINPUT_EVENT_DEVICE_ADDED: {
        libinput_device *device = libinput_event_get_device(event);
        qInfo().noquote() << "B.QS input:" << libinput_device_get_name(device);
        break;
    }
    case LIBINPUT_EVENT_POINTER_MOTION: {
        libinput_event_pointer *pointer = libinput_event_get_pointer_event(event);
        const QPointF delta(libinput_event_pointer_get_dx(pointer),
                            libinput_event_pointer_get_dy(pointer));
        const QPointF unaccelerated(libinput_event_pointer_get_dx_unaccelerated(pointer),
                                    libinput_event_pointer_get_dy_unaccelerated(pointer));
        const bool locked = m_compositor->handleRelativeMouseMove(
                delta, unaccelerated, libinput_event_pointer_get_time_usec(pointer));
        if (!locked)
            movePointerTo(m_pointer + delta);
        reportRate(libinput_event_pointer_get_time_usec(pointer));
        break;
    }
    case LIBINPUT_EVENT_POINTER_MOTION_ABSOLUTE: {
        libinput_event_pointer *pointer = libinput_event_get_pointer_event(event);
        movePointerTo(QPointF(
            m_bounds.x() + libinput_event_pointer_get_absolute_x_transformed(pointer, m_bounds.width()),
            m_bounds.y() + libinput_event_pointer_get_absolute_y_transformed(pointer, m_bounds.height())));
        reportRate(libinput_event_pointer_get_time_usec(pointer));
        break;
    }
    case LIBINPUT_EVENT_POINTER_BUTTON: {
        flushMotion();
        libinput_event_pointer *pointer = libinput_event_get_pointer_event(event);
        const Qt::MouseButton button = mouseButton(libinput_event_pointer_get_button(pointer));
        if (button == Qt::NoButton)
            break;

        const QPoint position = m_pointer.toPoint();
        if (libinput_event_pointer_get_button_state(pointer) == LIBINPUT_BUTTON_STATE_PRESSED) {
            m_buttons |= button;
            m_compositor->handleMousePress(position, button);
        } else {
            m_buttons &= ~button;
            // Qt reports what is still held after the release, and so do we.
            m_compositor->handleMouseRelease(position, button, m_buttons);
        }
        emit pointerMoved(position);
        break;
    }
    case LIBINPUT_EVENT_POINTER_SCROLL_WHEEL:
    case LIBINPUT_EVENT_POINTER_SCROLL_FINGER:
    case LIBINPUT_EVENT_POINTER_SCROLL_CONTINUOUS: {
        flushMotion();
        libinput_event_pointer *pointer = libinput_event_get_pointer_event(event);
        const auto axis = [pointer](libinput_pointer_axis which) {
            return libinput_event_pointer_has_axis(pointer, which)
                    ? libinput_event_pointer_get_scroll_value_v120(pointer, which)
                    : 0.0;
        };
        // Both count a detent as 120, but libinput measures where the content
        // goes and Qt where the wheel turns, so the sign flips.
        const QPoint delta(qRound(-axis(LIBINPUT_POINTER_AXIS_SCROLL_HORIZONTAL)),
                           qRound(-axis(LIBINPUT_POINTER_AXIS_SCROLL_VERTICAL)));
        if (!delta.isNull())
            m_compositor->handleMouseWheel(delta);
        break;
    }
    case LIBINPUT_EVENT_KEYBOARD_KEY: {
        flushMotion();
        libinput_event_keyboard *keyboard = libinput_event_get_keyboard_event(event);
        const quint32 code = libinput_event_keyboard_get_key(keyboard);
        const bool pressed =
            libinput_event_keyboard_get_key_state(keyboard) == LIBINPUT_KEY_STATE_PRESSED;

        if (m_debug) {
            qInfo("B.QS key: %s evdev %u -> scan %u (shell key 0x%x) from %s",
                  pressed ? "press  " : "release", code, code + 8, shellKey(code),
                  libinput_device_get_name(libinput_event_get_device(event)));
        }

        // Qt's Wayland seat wants the scan code in the X11 convention, which is
        // the evdev code plus eight.
        const int qtKey = shellKey(code);
        const QString text = (qtKey >= Qt::Key_0 && qtKey <= Qt::Key_9) || qtKey == Qt::Key_Minus
                ? QString(QChar(qtKey)) : QString();
        QKeyEvent key(pressed ? QEvent::KeyPress : QEvent::KeyRelease, qtKey,
                      Qt::NoModifier, code + 8, code, 0, text);
        if (pressed)
            m_compositor->handleKeyPress(&key);
        else
            m_compositor->handleKeyRelease(&key);
        break;
    }
    default:
        break;
    }
}

void LibinputSeat::movePointerTo(const QPointF &position)
{
    const QPoint constrained = m_compositor->displayManager()->constrainPointer(position.toPoint());
    m_pointer = constrained == position.toPoint() ? position : QPointF(constrained);
    m_motionPending = true;
    ++m_rawMotion;
}

//! Deliver the position the accumulated motion arrived at, once.
void LibinputSeat::flushMotion()
{
    if (!m_motionPending)
        return;

    m_motionPending = false;
    ++m_deliveredMotion;
    const QPoint position = m_pointer.toPoint();
    m_compositor->handleMouseMove(position);
    emit pointerMoved(position);
}

/*!
 * Report how well B.QS is keeping up with the pointer, under BQS_INPUT_DEBUG.
 *
 * The lag is measured the way libinput measures it for its own "your system is
 * too slow" warning: from the timestamp the kernel put on the event to the
 * moment we reach it. Both are CLOCK_MONOTONIC microseconds.
 */
void LibinputSeat::reportRate(quint64 eventTimeUsec)
{
    if (!m_debug)
        return;

    struct timespec now = {};
    clock_gettime(CLOCK_MONOTONIC, &now);
    const quint64 nowUsec = quint64(now.tv_sec) * 1000000 + quint64(now.tv_nsec) / 1000;
    m_worstLagUsec = qMax(m_worstLagUsec, qint64(nowUsec - eventTimeUsec));

    if (m_reportedAt == 0)
        m_reportedAt = nowUsec;
    const quint64 elapsed = nowUsec - m_reportedAt;
    if (elapsed < 1000000)
        return;

    qInfo("B.QS input: %d motion events in %.1f s delivered as %d moves, worst lag %.1f ms",
          m_rawMotion, double(elapsed) / 1e6, m_deliveredMotion, double(m_worstLagUsec) / 1000.0);
    m_reportedAt = nowUsec;
    m_rawMotion = 0;
    m_deliveredMotion = 0;
    m_worstLagUsec = 0;
}

} // namespace bqs::platform
