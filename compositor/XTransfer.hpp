#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QStringList>

#include <xcb/xcb.h>

#include <functional>

namespace bqs {

class SelectionSource;

/*!
 * Data on its way between X11 and Wayland clients, by way of an X11 selection.
 *
 * What a Wayland client has is offered to X11 by owning the selection, and what
 * its X11 owner has can be sent to a Wayland client. Either way data is only
 * fetched when somebody asks for it. Large data goes in pieces, ICCCM's INCR.
 *
 * What is offered, when, and to whom is for those to say who build on this.
 */
class XTransfer : public QObject
{
    Q_OBJECT

public:
    ~XTransfer() override;

    //! Every event of the connection; those of others are left alone.
    virtual void handleEvent(const xcb_generic_event_t *event);

protected:
    //! A type of data, as Wayland clients know it and as the X11 owner does.
    struct Type
    {
        QString mimeType;
        xcb_atom_t target;
    };
    using Received = std::function<void(const QByteArray *data)>;

    enum Atom { Targets, Timestamp, Incr, Delete, Null, Utf8String, Text, Property, AtomCount };

    //! For the selection X11 knows as \a name.
    XTransfer(xcb_connection_t *connection, xcb_screen_t *screen, const QByteArray &name, QObject *parent);

    //! What X11 clients may have now, or null.
    virtual SelectionSource *offered() const = 0;
    virtual void ownerChanged(xcb_window_t owner) = 0;

    xcb_connection_t *connection() const { return m_connection; }
    xcb_screen_t *screen() const { return m_screen; }
    //! B.QS's, which owns the selection for Wayland clients. None if this cannot work.
    xcb_window_t window() const { return m_window; }
    xcb_atom_t atom(Atom atom) const { return m_atoms[atom]; }
    xcb_atom_t intern(const QByteArray &name);

    void own();
    void disown();
    QList<xcb_atom_t> targetsOf(const SelectionSource *source);

    QList<Type> typesOf(const QList<xcb_atom_t> &targets);
    static QStringList mimeTypesOf(const QList<Type> &types);
    void send(const QList<Type> &types, const QString &mimeType, int fd);
    void request(xcb_atom_t target, Received received);
    //! The time to give the owner with each request, by which some tell what is wanted.
    void setRequestTime(xcb_timestamp_t time) { m_requestTime = time; }

private:
    struct Incoming;
    struct Outgoing;

    // Wayland to X11.
    void notify(const Outgoing *transfer, xcb_atom_t property);
    void handleRequest(const xcb_selection_request_event_t *event);
    bool answer(Outgoing *transfer);
    void deliver(Outgoing *transfer);
    void sendNextPiece(Outgoing *transfer);
    void remove(Outgoing *transfer);

    // X11 to Wayland.
    void readProperty(Incoming *transfer);
    void finish(Incoming *transfer, bool complete);
    void fetch(xcb_atom_t target, int fd);

    xcb_connection_t *m_connection = nullptr;
    xcb_screen_t *m_screen = nullptr;
    xcb_atom_t m_name = XCB_ATOM_NONE;
    xcb_atom_t m_atoms[AtomCount] = {};
    quint8 m_xfixesEvent = 0;
    xcb_window_t m_window = XCB_WINDOW_NONE;
    xcb_timestamp_t m_ownedSince = XCB_CURRENT_TIME;
    xcb_timestamp_t m_requestTime = XCB_CURRENT_TIME;

    QList<Outgoing *> m_outgoing;
    QHash<xcb_window_t, Incoming *> m_incoming;
};

} // namespace bqs
