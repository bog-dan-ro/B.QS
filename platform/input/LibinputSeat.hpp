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
    explicit LibinputSeat(Compositor *compositor, QObject *parent = nullptr);
    ~LibinputSeat() override;

    //! Open seat0. \a outputGeometry is the area the pointer stays inside.
    bool start(const QRect &outputGeometry);

    QPoint pointerPosition() const;

Q_SIGNALS:
    void pointerMoved(const QPoint &position);

private:
    void dispatch();
    void handleEvent(libinput_event *event);
    void movePointerTo(const QPointF &position);

    Compositor *m_compositor = nullptr;
    udev *m_udev = nullptr;
    libinput *m_libinput = nullptr;
    QRect m_bounds;
    QPointF m_pointer;
    Qt::MouseButtons m_buttons;
};

} // namespace platform
} // namespace bqs
