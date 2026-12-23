#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>

#include <xcb/xcb.h>

#include <functional>

namespace bqs {

class DataDevice;
class SelectionSource;

/*!
 * One clipboard for X11 and Wayland applications.
 *
 * What a Wayland client copies is offered to X11 by owning the CLIPBOARD
 * selection, and what an X11 client copies becomes a SelectionSource of the
 * DataDevice. Data is only fetched when somebody pastes. Large data goes in
 * pieces, ICCCM's INCR.
 *
 * Wayland shows the clipboard to the client with the keyboard and to nobody
 * else. X11 has no such rule, so B.QS keeps it: requests are answered only
 * while an X11 window has the keyboard.
 */
class XClipboard final : public QObject
{
    Q_OBJECT

public:
    XClipboard(xcb_connection_t *connection, xcb_screen_t *screen, DataDevice *dataDevice,
               std::function<bool()> x11HasKeyboard, QObject *parent = nullptr);
    ~XClipboard() override;

    //! Every event of the connection; those of others are left alone.
    void handleEvent(const xcb_generic_event_t *event);

private:
    class Source;
    struct Incoming;
    struct Outgoing;
    using Received = std::function<void(const QByteArray *data)>;

    enum Atom { Clipboard, Targets, Timestamp, Incr, Utf8String, Text, Transfer, AtomCount };

    xcb_atom_t intern(const QByteArray &name);
    void notify(const Outgoing *transfer, xcb_atom_t property);

    // Wayland to X11.
    void ownSelection();
    void handleRequest(const xcb_selection_request_event_t *event);
    bool answer(Outgoing *transfer);
    void deliver(Outgoing *transfer);
    void sendNextPiece(Outgoing *transfer);
    void remove(Outgoing *transfer);

    // X11 to Wayland.
    void handleOwnerChange(xcb_window_t owner, xcb_timestamp_t time);
    void offerTargets(const QByteArray &targets);
    void request(xcb_atom_t target, Received received);
    void readProperty(Incoming *transfer);
    void finish(Incoming *transfer, bool complete);
    void fetch(xcb_atom_t target, int fd);

    xcb_connection_t *m_connection = nullptr;
    xcb_screen_t *m_screen = nullptr;
    QPointer<DataDevice> m_dataDevice;
    std::function<bool()> m_x11HasKeyboard;
    xcb_atom_t m_atoms[AtomCount] = {};
    quint8 m_xfixesEvent = 0;
    //! Owns the selection for Wayland clients.
    xcb_window_t m_window = XCB_WINDOW_NONE;
    xcb_timestamp_t m_ownedSince = XCB_CURRENT_TIME;
    //! What an X11 client has copied, while that is the selection.
    QPointer<SelectionSource> m_source;
    //! Tells the answer of an earlier owner from that of the present one.
    quint32 m_ownerChange = 0;

    QList<Outgoing *> m_outgoing;
    QHash<xcb_window_t, Incoming *> m_incoming;
};

} // namespace bqs
