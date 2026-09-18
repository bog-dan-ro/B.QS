#include "platform/SeatSession.hpp"

#include <QDebug>
#include <QSocketNotifier>

// libseat.h carries no C++ linkage guard of its own.
extern "C" {
#include <libseat.h>
}

namespace bqs::platform {
namespace {

void logSeat(libseat_log_level level, const char *format, va_list args)
{
    if (level > LIBSEAT_LOG_LEVEL_INFO)
        return;

    const QString message = QString::vasprintf(format, args);
    qInfo().noquote() << "B.QS seat:" << message.trimmed();
}

} // namespace

SeatSession::SeatSession(QObject *parent) : QObject(parent) { }

SeatSession::~SeatSession()
{
    if (m_seat)
        libseat_close_seat(m_seat);
}

bool SeatSession::open()
{
    libseat_set_log_handler(logSeat);
    libseat_set_log_level(LIBSEAT_LOG_LEVEL_INFO);

    static const libseat_seat_listener listener = { handleEnable, handleDisable };
    m_seat = libseat_open_seat(&listener, this);
    if (!m_seat) {
        qWarning("B.QS could not take a seat: %s", strerror(errno));
        return false;
    }

    // The seat is not usable until the provider enables it, which it does
    // through the listener on one of the first dispatches.
    while (!m_active) {
        if (libseat_dispatch(m_seat, -1) < 0) {
            qWarning("B.QS was not given its seat: %s", strerror(errno));
            libseat_close_seat(m_seat);
            m_seat = nullptr;
            return false;
        }
    }

    auto *notifier = new QSocketNotifier(libseat_get_fd(m_seat), QSocketNotifier::Read, this);
    connect(notifier, &QSocketNotifier::activated, this, &SeatSession::dispatch);
    return true;
}

bool SeatSession::isActive() const
{
    return m_active;
}

int SeatSession::openDevice(const QString &path)
{
    if (!m_seat)
        return -1;

    int fd = -1;
    const int id = libseat_open_device(m_seat, path.toLocal8Bit().constData(), &fd);
    if (id < 0) {
        qWarning("B.QS could not open %s through its seat: %s", qPrintable(path), strerror(errno));
        return -1;
    }
    m_deviceIds.insert(fd, id);
    return fd;
}

void SeatSession::closeDevice(int fd)
{
    const auto it = m_deviceIds.constFind(fd);
    if (it == m_deviceIds.constEnd() || !m_seat)
        return;

    libseat_close_device(m_seat, *it);
    m_deviceIds.erase(it);
}

void SeatSession::handleEnable(libseat *, void *userdata)
{
    auto *self = static_cast<SeatSession *>(userdata);
    if (self->m_active)
        return;

    self->m_active = true;
    emit self->activeChanged(true);
}

void SeatSession::handleDisable(libseat *seat, void *userdata)
{
    auto *self = static_cast<SeatSession *>(userdata);
    self->m_active = false;
    emit self->activeChanged(false);

    // The provider takes the devices away whether or not we answer; answering
    // is what lets it hand the seat to the next session cleanly.
    libseat_disable_seat(seat);
}

void SeatSession::dispatch()
{
    if (m_seat)
        libseat_dispatch(m_seat, 0);
}

} // namespace bqs::platform
