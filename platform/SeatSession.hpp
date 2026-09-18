#pragma once

#include <QHash>
#include <QObject>
#include <QString>

struct libseat;

namespace bqs::platform {

/*!
 * The session B.QS runs in, through libseat.
 *
 * Driving a real output means holding devices that belong to a seat: the card,
 * and every evdev node. Opening them directly works only as root, leaves the
 * text console live underneath - so every keystroke also reaches the getty that
 * owns the VT - and makes switching away from B.QS impossible.
 *
 * libseat hands that to a session provider (logind or seatd when there is one,
 * and its own builtin backend when B.QS is started as root from a terminal).
 * The provider puts the VT into graphics mode with the keyboard detached, and
 * tells B.QS when its devices are taken away and given back.
 */
class SeatSession final : public QObject
{
    Q_OBJECT

public:
    explicit SeatSession(QObject *parent = nullptr);
    ~SeatSession() override;

    //! Take the seat. Returns false if no session provider would give it to us.
    bool open();

    bool isActive() const;

    /*!
     * Open a device belonging to the seat.
     *
     * Returns the file descriptor, or -1. The session keeps ownership: the
     * descriptor stays valid across a switch away and back, but the device
     * behind it does nothing while another session holds the seat.
     */
    int openDevice(const QString &path);
    void closeDevice(int fd);

Q_SIGNALS:
    //! The seat has been handed to B.QS, or taken away from it.
    void activeChanged(bool active);

private:
    static void handleEnable(libseat *seat, void *userdata);
    static void handleDisable(libseat *seat, void *userdata);
    void dispatch();

    libseat *m_seat = nullptr;
    QHash<int, int> m_deviceIds;
    bool m_active = false;
};

} // namespace bqs::platform
