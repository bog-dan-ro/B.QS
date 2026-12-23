#include "compositor/XDrag.hpp"

#include "compositor/Drag.hpp"

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <utility>

namespace bqs {

namespace {

constexpr const char *kXdndAtomNames[] = {
    "XdndAware", "XdndTypeList", "XdndEnter", "XdndPosition", "XdndStatus", "XdndLeave", "XdndDrop", "XdndFinished",
    "XdndActionList", "XdndActionCopy", "XdndActionMove", "XdndActionAsk",
};

constexpr quint32 kVersion = 5;
//! Older ones, all from before 1999, say too little of what they do.
constexpr quint32 kOldestVersion = 3;
//! An X11 client that has not dropped anything this long after the release will not.
constexpr int kReleaseTimeoutMs = 2000;

} // namespace

// Wayland to X11

//! An X11 window with a drag from a Wayland client over it.
class XDrag::Target final : public DragTarget
{
public:
    Target(XDrag *xdnd, DragSource *source, xcb_window_t window, quint32 version, const QPoint &origin)
        : m_xdnd(xdnd), m_source(source), m_window(window), m_version(version), m_origin(origin)
    {
        const QList<quint32> types = xdnd->targetsOf(source);
        Message message{xdnd->window(), version << 24 | (types.size() > 3 ? 1u : 0u)};
        std::copy_n(types.cbegin(), std::min<qsizetype>(3, types.size()), message.begin() + 2);
        xdnd->setAtoms(XdndTypeList, types);
        xdnd->sendMessage(window, XdndEnter, message);
    }

    xcb_window_t window() const { return m_window; }
    DragSource *source() const { return m_source; }

    void move(const QPointF &position) override
    {
        m_position = m_origin + position.toPoint();
        m_moved = true;
        sendPosition();
    }
    void suggest(uint action, uint actions) override
    {
        if (actions == m_actions && action == m_suggested)
            return;
        m_suggested = action;
        m_actions = actions;
        // Qt chooses from these, and does not see the keys that are held.
        QList<quint32> atoms;
        for (uint possible : {CopyAction, MoveAction, AskAction}) {
            if (m_xdnd && (actions & possible))
                atoms.append(m_xdnd->atomOf(possible));
        }
        if (m_xdnd)
            m_xdnd->setAtoms(XdndActionList, atoms);
        if (!m_asked)
            return;
        m_moved = true;
        sendPosition();
    }
    void leave() override
    {
        if (m_xdnd && !m_dropped)
            m_xdnd->sendMessage(m_window, XdndLeave, {m_xdnd->window()});
    }
    void drop() override
    {
        m_dropping = true;
        if (!m_waiting)
            sendDrop();
    }
    void setAction(uint) override {}

    // It says that it takes the drag, not as what.
    QString mimeType() const override { return m_action && m_source ? m_source->mimeTypes().value(0) : QString(); }
    uint actions() const override { return m_action; }
    uint preferredAction() const override { return m_action; }

    void handleStatus(const Message &status)
    {
        if (m_dropped)
            return;
        m_waiting = false;
        m_action = status[1] & 1 ? m_xdnd->actionOf(status[4]) : uint(NoAction);
        if (m_moved)
            sendPosition();
        else if (m_dropping)
            sendDrop();
        if (!m_dropping)
            emit answered();
    }
    void handleFinished(const Message &result)
    {
        if (!m_dropped)
            return;
        // Before version 5 it could not say whether it failed, or what it did.
        const bool taken = m_version < 5 || result[1] & 1;
        const uint action = m_version < 5 || !result[2] ? m_action : m_xdnd->actionOf(result[2]);
        // The original must not go for what was only copied after all.
        const bool kept = m_action == MoveAction && action != MoveAction;
        if (m_action == AskAction) {
            m_action = action;
            emit answered();
        }
        emit finished(taken && !kept);
    }
    void handleDestroyed()
    {
        m_dropped = true;
        emit finished(false);
    }
    //! Another drag needs the selection. If this one was dropped, it cannot be completed any more.
    void handleSelectionLost()
    {
        if (m_dropping)
            handleDestroyed();
    }

private:
    //! One at a time: the next one waits for the answer to this.
    void sendPosition()
    {
        if (m_waiting || !m_xdnd)
            return;
        m_moved = false;
        m_waiting = m_asked = true;
        const quint32 position = quint32(m_position.x()) << 16 | (quint32(m_position.y()) & 0xffff);
        m_xdnd->sendMessage(m_window, XdndPosition, {m_xdnd->window(), 0, position, XCB_CURRENT_TIME,
                                                     m_xdnd->atomOf(m_suggested)});
    }
    void sendDrop()
    {
        if (!m_xdnd)
            return;
        // It may have changed its mind while the drop waited for its answer.
        m_xdnd->sendMessage(m_window, m_action ? XdndDrop : XdndLeave, {m_xdnd->window(), 0, XCB_CURRENT_TIME});
        m_dropped = true;
        if (!m_action)
            emit finished(false);
    }

    QPointer<XDrag> m_xdnd;
    QPointer<DragSource> m_source;
    xcb_window_t m_window;
    quint32 m_version;
    QPoint m_origin;
    QPoint m_position;
    uint m_suggested = NoAction;
    uint m_actions = NoAction;
    //! What it would do, or none if it does not want it.
    uint m_action = NoAction;
    //! There is something to tell since the last position.
    bool m_moved = false;
    bool m_asked = false;
    bool m_waiting = false;
    bool m_dropping = false;
    bool m_dropped = false;
};

// X11 to Wayland

//! What an X11 client drags.
class XDrag::Source final : public DragSource
{
public:
    explicit Source(XDrag *xdnd) : DragSource(xdnd), m_xdnd(xdnd) {}

    QStringList mimeTypes() const override { return mimeTypesOf(m_types); }
    void send(const QString &mimeType, int fd) override { m_xdnd->send(m_types, mimeType, fd); }
    uint actions() const override { return m_actions; }

    void accepted(const QString &mimeType) override
    {
        m_accepted = !mimeType.isEmpty();
        if (!m_dropped)
            sendStatus();
    }
    void setAction(uint action) override
    {
        m_action = action;
        if (!m_dropped)
            sendStatus();
    }
    void dropPerformed() override {}
    void finish() override
    {
        if (std::exchange(m_finished, true))
            return;
        if (m_action != MoveAction) {
            sendTo(m_xdnd->connection(), finishedMessage(true));
            return;
        }
        // Some delete the original when asked to, others when they hear of the move.
        m_xdnd->request(m_xdnd->atom(Delete), [finished = finishedMessage(true), connection = m_xdnd->connection()]
                        (const QByteArray *) { sendTo(connection, finished); });
    }
    void cancel() override
    {
        if (m_dropped && !std::exchange(m_finished, true))
            sendTo(m_xdnd->connection(), finishedMessage(false));
        deleteLater();
    }

    //! The client has found the window that stands in for the Wayland ones.
    bool isInside() const { return m_window != XCB_WINDOW_NONE; }
    xcb_window_t window() const { return m_window; }
    void enter(xcb_window_t window, const QList<Type> &types)
    {
        m_window = window;
        m_types = types;
    }
    void leave() { m_window = XCB_WINDOW_NONE; }
    void drop() { m_dropped = true; }

    //! The client proposes \a action, by the keys that are held, and lists what else it can do.
    void propose(uint action)
    {
        if (action == std::exchange(m_proposed, action))
            return;
        m_actions = action;
        const QList<quint32> others = m_xdnd->readProperty(m_window, XdndActionList);
        for (xcb_atom_t other : others)
            m_actions |= m_xdnd->actionOf(other);
        if (action == AskAction && others.isEmpty())
            m_actions = AllActions;
        emit actionsChanged();
    }
    void sendStatus()
    {
        if (!isInside())
            return;
        // No rectangle: it is to tell of every move, wherever that is.
        const bool takes = m_accepted && m_action;
        m_xdnd->sendMessage(m_window, XdndStatus, {m_xdnd->m_proxy, 2u | (takes ? 1u : 0u), 0, 0,
                                                   takes ? m_xdnd->atomOf(m_action) : xcb_atom_t(XCB_ATOM_NONE)});
    }

private:
    xcb_client_message_event_t finishedMessage(bool taken) const
    {
        xcb_client_message_event_t event = {};
        event.response_type = XCB_CLIENT_MESSAGE;
        event.format = 32;
        event.window = m_window;
        event.type = m_xdnd->m_xdnd[XdndFinished];
        event.data.data32[0] = m_xdnd->m_proxy;
        event.data.data32[1] = taken;
        event.data.data32[2] = taken ? m_xdnd->atomOf(m_action) : xcb_atom_t(XCB_ATOM_NONE);
        return event;
    }
    static void sendTo(xcb_connection_t *connection, const xcb_client_message_event_t &event)
    {
        xcb_send_event(connection, 0, event.window, XCB_EVENT_MASK_NO_EVENT, reinterpret_cast<const char *>(&event));
        xcb_flush(connection);
    }

    XDrag *m_xdnd;
    xcb_window_t m_window = XCB_WINDOW_NONE;
    QList<Type> m_types;
    uint m_proposed = NoAction;
    uint m_actions = CopyAction;
    uint m_action = NoAction;
    bool m_accepted = false;
    bool m_dropped = false;
    bool m_finished = false;
};

XDrag::XDrag(xcb_connection_t *connection, xcb_screen_t *screen, wl_client *x11Client, QObject *parent)
    : XTransfer(connection, screen, "XdndSelection", parent), m_x11Client(x11Client)
{
    static_assert(std::size(kXdndAtomNames) == XdndAtomCount);
    if (!window())
        return;
    for (int index = 0; index < XdndAtomCount; ++index)
        m_xdnd[index] = intern(kXdndAtomNames[index]);

    m_proxy = xcb_generate_id(connection);
    const quint32 overrideRedirect = 1;
    xcb_create_window(connection, 0, m_proxy, screen->root, 0, 0, 32767, 32767, 0, XCB_WINDOW_CLASS_INPUT_ONLY,
                      XCB_COPY_FROM_PARENT, XCB_CW_OVERRIDE_REDIRECT, &overrideRedirect);
    xcb_change_property(connection, XCB_PROP_MODE_REPLACE, m_proxy, m_xdnd[XdndAware], XCB_ATOM_ATOM, 32, 1, &kVersion);

    m_released.setSingleShot(true);
    m_released.setInterval(kReleaseTimeoutMs);
    connect(&m_released, &QTimer::timeout, this, [this] {
        if (m_drag)
            m_drag->cancel();
    });
}

XDrag::~XDrag()
{
    // It still talks to its source and to this.
    delete m_drag;
}

void XDrag::handleEvent(const xcb_generic_event_t *event)
{
    XTransfer::handleEvent(event);

    const quint8 type = event->response_type & 0x7F;
    if (type == XCB_DESTROY_NOTIFY) {
        const auto *destroyed = reinterpret_cast<const xcb_destroy_notify_event_t *>(event);
        if (m_target && m_target->window() == destroyed->window)
            m_target->handleDestroyed();
        return;
    }
    if (type != XCB_CLIENT_MESSAGE)
        return;

    const auto *message = reinterpret_cast<const xcb_client_message_event_t *>(event);
    if (message->format != 32)
        return;
    if (m_proxy && message->window == m_proxy) {
        handleSourceMessage(message);
    } else if (window() && message->window == window() && m_target
               && message->data.data32[0] == m_target->window()) {
        Message data;
        std::copy_n(message->data.data32, data.size(), data.begin());
        if (message->type == m_xdnd[XdndStatus]) {
            m_target->handleStatus(data);
        } else if (message->type == m_xdnd[XdndFinished]) {
            m_target->handleFinished(data);
        }
    }
}

void XDrag::sendMessage(xcb_window_t window, XdndAtom type, const Message &data) const
{
    xcb_client_message_event_t event = {};
    event.response_type = XCB_CLIENT_MESSAGE;
    event.format = 32;
    event.window = window;
    event.type = m_xdnd[type];
    std::copy(data.begin(), data.end(), event.data.data32);
    xcb_send_event(connection(), 0, window, XCB_EVENT_MASK_NO_EVENT, reinterpret_cast<const char *>(&event));
    xcb_flush(connection());
}

void XDrag::setAtoms(XdndAtom property, const QList<quint32> &atoms) const
{
    xcb_change_property(connection(), XCB_PROP_MODE_REPLACE, window(), m_xdnd[property], XCB_ATOM_ATOM, 32,
                        quint32(atoms.size()), atoms.constData());
}

QList<quint32> XDrag::readProperty(xcb_window_t window, XdndAtom property) const
{
    std::unique_ptr<xcb_get_property_reply_t, decltype(&free)> reply(
            xcb_get_property_reply(connection(), xcb_get_property(connection(), 0, window, m_xdnd[property],
                                                                  XCB_ATOM_ATOM, 0, 1024), nullptr),
            &free);
    if (!reply || reply->format != 32)
        return {};
    const auto *values = static_cast<const quint32 *>(xcb_get_property_value(reply.get()));
    return {values, values + xcb_get_property_value_length(reply.get()) / int(sizeof(quint32))};
}

uint XDrag::actionOf(xcb_atom_t atom) const
{
    // XDND has more of them, and all leave the original alone.
    return atom == m_xdnd[XdndActionMove] ? MoveAction : atom == m_xdnd[XdndActionAsk] ? AskAction : CopyAction;
}

xcb_atom_t XDrag::atomOf(uint action) const
{
    return m_xdnd[action == MoveAction ? XdndActionMove : action == AskAction ? XdndActionAsk : XdndActionCopy];
}

DragTarget *XDrag::enter(DragSource *source, xcb_window_t window, const QPoint &origin)
{
    if (!source || !this->window())
        return nullptr;
    const quint32 version = readProperty(window, XdndAware).value(0);
    if (version < kOldestVersion)
        return nullptr;

    // There is one selection for all drags: an earlier one, still not done, has lost it.
    if (m_target)
        m_target->handleSelectionLost();
    own();
    m_target = new Target(this, source, window, std::min(version, kVersion), origin);
    return m_target;
}

SelectionSource *XDrag::offered() const
{
    return m_target ? m_target->source() : nullptr;
}

void XDrag::ownerChanged(xcb_window_t owner)
{
    // Whatever was dragged before can no longer be had.
    if (m_drag)
        m_drag->cancel();
    if (owner == window() || owner == XCB_WINDOW_NONE)
        return;

    m_raised = XCB_WINDOW_NONE;
    m_source = new Source(this);
    m_drag = new Drag(m_source, m_x11Client, nullptr, this);
    connect(m_drag, &Drag::ended, this, [this] {
        m_released.stop();
        setProxyShown(false);
    });
    connect(m_drag, &QObject::destroyed, m_source, &QObject::deleteLater);
    emit dragRequested(m_drag);
}

bool XDrag::move(xcb_window_t window)
{
    setProxyShown(window == XCB_WINDOW_NONE);
    if (window != XCB_WINDOW_NONE && window != std::exchange(m_raised, window)) {
        // B.QS keeps the order of windows to itself, but the client looks for the topmost at the pointer.
        const quint32 above = XCB_STACK_MODE_ABOVE;
        xcb_configure_window(connection(), window, XCB_CONFIG_WINDOW_STACK_MODE, &above);
        xcb_flush(connection());
    }
    return m_proxyShown && m_source && m_source->isInside();
}

void XDrag::release()
{
    // A client that is over an X11 window, or has left after Escape, drops nothing here.
    if (m_proxyShown && m_source && m_source->isInside())
        m_released.start();
    else if (m_drag)
        m_drag->cancel();
}

void XDrag::setProxyShown(bool shown)
{
    if (shown == m_proxyShown)
        return;
    m_proxyShown = shown;
    if (shown) {
        const quint32 above = XCB_STACK_MODE_ABOVE;
        xcb_configure_window(connection(), m_proxy, XCB_CONFIG_WINDOW_STACK_MODE, &above);
        xcb_map_window(connection(), m_proxy);
        m_raised = XCB_WINDOW_NONE;
    } else {
        xcb_unmap_window(connection(), m_proxy);
    }
    xcb_flush(connection());
}

//! What the X11 client says to the window that stands in for the Wayland ones.
void XDrag::handleSourceMessage(const xcb_client_message_event_t *event)
{
    const quint32 *data = event->data.data32;
    const bool known = m_source && m_drag
            && (event->type == m_xdnd[XdndEnter] || (m_source->isInside() && data[0] == m_source->window()));
    if (!known) {
        // It is late: this is over. But it may well wait for the answer.
        if (event->type == m_xdnd[XdndPosition])
            sendMessage(data[0], XdndStatus, {m_proxy, 2});
        else if (event->type == m_xdnd[XdndDrop])
            sendMessage(data[0], XdndFinished, {m_proxy});
        return;
    }

    if (event->type == m_xdnd[XdndEnter]) {
        const QList<quint32> types = data[1] & 1 ? readProperty(data[0], XdndTypeList)
                                                 : QList<quint32>(data + 2, data + 5);
        m_source->enter(data[0], typesOf(types));
        emit changed();
    } else if (event->type == m_xdnd[XdndPosition]) {
        setRequestTime(data[3]);
        const uint action = actionOf(data[4]);
        m_source->propose(action);
        m_drag->want(action);
        m_source->sendStatus();
    } else if (event->type == m_xdnd[XdndLeave]) {
        m_source->leave();
        if (m_released.isActive())
            m_drag->cancel();
        else
            emit changed();
    } else if (event->type == m_xdnd[XdndDrop]) {
        setRequestTime(data[2]);
        m_source->drop();
        if (!m_drag->drop())
            m_drag->cancel();
    }
}

} // namespace bqs
