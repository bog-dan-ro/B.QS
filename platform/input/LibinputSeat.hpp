#pragma once

#include <QObject>
#include <QPointF>
#include <QRect>

struct libinput;
struct libinput_event;
struct udev;

namespace bqs {

class Compositor;

namespace platform {

class SeatSession;

/*!
 * Physical input for the DRM/KMS backend.
 *
 * With no X server and no host compositor there is nobody to deliver events, so
 * B.QS reads the evdev devices itself through libinput and turns them into the
 * same compositor calls the nested backend makes from Qt's events.
 *
 * It also keeps the pointer position, which on a real output is B.QS's own: a
 * mouse reports movement, not a place on the screen.
 */
class LibinputSeat final : public QObject
{
    Q_OBJECT

public:
    LibinputSeat(Compositor *compositor, SeatSession *session, QObject *parent = nullptr);
    ~LibinputSeat() override;

    //! Open seat0. \a outputGeometry is the area the pointer stays inside.
    bool start(const QRect &outputGeometry);

    QPoint pointerPosition() const;

    //! Stop reading the devices while another session holds the seat.
    void setSuspended(bool suspended);

Q_SIGNALS:
    void pointerMoved(const QPoint &position);

private:
    void dispatch();
    void handleEvent(libinput_event *event);
    void movePointerTo(const QPointF &position);
    void flushMotion();
    void reportRate(quint64 eventTimeUsec);

    Compositor *m_compositor = nullptr;
    SeatSession *m_session = nullptr;
    udev *m_udev = nullptr;
    libinput *m_libinput = nullptr;
    QRect m_bounds;
    QPointF m_pointer;
    Qt::MouseButtons m_buttons;
    bool m_motionPending = false;

    // BQS_INPUT_DEBUG only: how far behind the device we are, per second.
    bool m_debug = false;
    quint64 m_reportedAt = 0;
    int m_rawMotion = 0;
    int m_deliveredMotion = 0;
    qint64 m_worstLagUsec = 0;
};

} // namespace platform
} // namespace bqs
