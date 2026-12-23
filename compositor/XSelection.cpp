#include "compositor/XSelection.hpp"

#include "compositor/Selection.hpp"

#include <QDebug>
#include <QSocketNotifier>
#include <QTimer>

#include <xcb/xfixes.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <memory>
#include <vector>

#include <fcntl.h>
#include <unistd.h>

namespace bqs {

namespace {

constexpr const char *kAtomNames[] = {
    "TARGETS", "TIMESTAMP", "INCR", "UTF8_STRING", "TEXT", "_BQS_SELECTION",
};

//! Data larger than this goes in pieces of this size.
constexpr qsizetype kPieceSize = 64 * 1024;
//! Nobody pastes more than this, but a broken client may never stop sending.
constexpr qsizetype kMaximumSize = 256 * 1024 * 1024;
//! A peer that has not moved a transfer for this long has forgotten it.
constexpr int kStallTimeoutMs = 10000;

const QString kUtf8Text = QStringLiteral("text/plain;charset=utf-8");
const QString kPlainText = QStringLiteral("text/plain");

template <typename T>
struct Freed
{
    void operator()(T *pointer) const { free(pointer); }
};
template <typename T>
using Reply = std::unique_ptr<T, Freed<T>>;

bool setNonBlocking(int fd)
{
    const int flags = fcntl(fd, F_GETFL);
    return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

//! Append what \a fd has. False once there will be no more; \a failed then says why.
bool readAvailable(int fd, QByteArray *data, bool *failed)
{
    char buffer[16 * 1024];
    for (;;) {
        const ssize_t count = ::read(fd, buffer, sizeof(buffer));
        if (count > 0) {
            data->append(buffer, count);
            *failed = data->size() > kMaximumSize;
            if (*failed)
                return false;
        } else if (count < 0 && errno == EINTR) {
            continue;
        } else {
            *failed = count < 0;
            return *failed && (errno == EAGAIN || errno == EWOULDBLOCK);
        }
    }
}

//! Writes data to a pipe as fast as its reader takes it, then goes away.
//! A reader that has gone is EPIPE, no signal: QProcess, which runs Xwayland, ignores SIGPIPE.
class PipeWriter final : public QObject
{
public:
    PipeWriter(int fd, const QByteArray &data, QObject *parent)
        : QObject(parent), m_fd(fd), m_data(data), m_notifier(fd, QSocketNotifier::Write)
    {
        setNonBlocking(fd);
        connect(&m_notifier, &QSocketNotifier::activated, this, &PipeWriter::write);
    }
    ~PipeWriter() override
    {
        m_notifier.setEnabled(false);
        ::close(m_fd);
    }

private:
    void write()
    {
        while (m_written < m_data.size()) {
            const ssize_t count = ::write(m_fd, m_data.constData() + m_written, m_data.size() - m_written);
            if (count < 0 && errno == EINTR)
                continue;
            if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
                return;
            if (count < 0)
                break; // The reader has seen enough.
            m_written += count;
        }
        m_notifier.setEnabled(false);
        deleteLater();
    }

    int m_fd;
    QByteArray m_data;
    qsizetype m_written = 0;
    QSocketNotifier m_notifier;
};

//! The type of \a source to use for X11's own names for text.
QString textType(const SelectionSource *source)
{
    const QStringList types = source->mimeTypes();
    for (const QString &wanted : {kUtf8Text, QStringLiteral("UTF8_STRING"), kPlainText}) {
        for (const QString &type : types) {
            if (type.compare(wanted, Qt::CaseInsensitive) == 0)
                return type;
        }
    }
    return {};
}

} // namespace

//! What an X11 client has selected, by the MIME types Wayland clients ask for.
class XSelection::Source final : public SelectionSource
{
public:
    struct Type {
        QString mimeType;
        xcb_atom_t target;
    };

    Source(XSelection *selection, const QList<Type> &types)
        : SelectionSource(selection), m_selection(selection), m_types(types)
    {
    }

    QStringList mimeTypes() const override
    {
        QStringList result;
        for (const Type &type : m_types)
            result.append(type.mimeType);
        return result;
    }

    void send(const QString &mimeType, int fd) override
    {
        for (const Type &type : m_types) {
            if (type.mimeType == mimeType) {
                m_selection->fetch(type.target, fd);
                return;
            }
        }
        ::close(fd);
    }

    void cancel() override { deleteLater(); }

private:
    XSelection *m_selection;
    QList<Type> m_types;
};

//! Data on its way from an X11 client, to a window made for it.
struct XSelection::Incoming final : QObject
{
    using QObject::QObject;

    xcb_window_t window = XCB_WINDOW_NONE;
    Received received;
    QByteArray data;
    bool inPieces = false;
    QTimer stalled;
};

//! An X11 client's request, and the data on its way from a Wayland client.
struct XSelection::Outgoing final : QObject
{
    using QObject::QObject;
    ~Outgoing() override
    {
        notifier.reset();
        if (fd >= 0)
            ::close(fd);
    }

    xcb_selection_request_event_t request = {};
    xcb_atom_t type = XCB_ATOM_NONE;
    //! The requestor's events B.QS already asked for, which must not be lost.
    quint32 eventMask = 0;
    int fd = -1;
    std::unique_ptr<QSocketNotifier> notifier;
    QByteArray data;
    qsizetype sent = 0;
    bool inPieces = false;
    QTimer stalled;
};

XSelection::XSelection(xcb_connection_t *connection, xcb_screen_t *screen, const QByteArray &name, Selection *shared,
                       std::function<bool()> x11HasKeyboard, QObject *parent)
    : QObject(parent), m_connection(connection), m_screen(screen), m_shared(shared),
      m_x11HasKeyboard(std::move(x11HasKeyboard))
{
    static_assert(std::size(kAtomNames) == AtomCount);
    m_name = intern(name);
    for (int index = 0; index < AtomCount; ++index)
        m_atoms[index] = intern(kAtomNames[index]);

    const xcb_query_extension_reply_t *xfixes = xcb_get_extension_data(connection, &xcb_xfixes_id);
    if (!xfixes || !xfixes->present) {
        qWarning() << "Xwayland has no XFIXES; X11 and Wayland applications will not share" << name;
        return;
    }
    // The server refuses every other XFIXES request before this one.
    Reply<xcb_xfixes_query_version_reply_t> version(xcb_xfixes_query_version_reply(
            connection, xcb_xfixes_query_version(connection, 1, 0), nullptr));
    m_xfixesEvent = xfixes->first_event;

    m_window = xcb_generate_id(connection);
    xcb_create_window(connection, XCB_COPY_FROM_PARENT, m_window, screen->root, 0, 0, 1, 1, 0,
                      XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual, 0, nullptr);
    xcb_xfixes_select_selection_input(connection, m_window, m_name,
                                      XCB_XFIXES_SELECTION_EVENT_MASK_SET_SELECTION_OWNER
                                              | XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_WINDOW_DESTROY
                                              | XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_CLIENT_CLOSE);

    connect(shared, &Selection::selectionChanged, this, &XSelection::ownSelection);
    ownSelection();
}

XSelection::~XSelection()
{
    const auto incoming = m_incoming.values();
    for (Incoming *transfer : incoming)
        finish(transfer, false);
}

xcb_atom_t XSelection::intern(const QByteArray &name)
{
    Reply<xcb_intern_atom_reply_t> reply(xcb_intern_atom_reply(
            m_connection, xcb_intern_atom(m_connection, 0, quint16(name.size()), name.constData()), nullptr));
    return reply ? reply->atom : xcb_atom_t(XCB_ATOM_NONE);
}

void XSelection::handleEvent(const xcb_generic_event_t *event)
{
    if (!m_window || !m_shared)
        return;

    const quint8 type = event->response_type & 0x7F;
    if (type == m_xfixesEvent + XCB_XFIXES_SELECTION_NOTIFY) {
        const auto *change = reinterpret_cast<const xcb_xfixes_selection_notify_event_t *>(event);
        if (change->selection == m_name)
            handleOwnerChange(change->owner, change->selection_timestamp);
    } else if (type == XCB_SELECTION_REQUEST) {
        // B.QS shares more than one selection, each with a window of its own.
        const auto *request = reinterpret_cast<const xcb_selection_request_event_t *>(event);
        if (request->owner == m_window)
            handleRequest(request);
    } else if (type == XCB_SELECTION_NOTIFY) {
        const auto *notify = reinterpret_cast<const xcb_selection_notify_event_t *>(event);
        if (Incoming *transfer = m_incoming.value(notify->requestor)) {
            if (notify->property == XCB_ATOM_NONE)
                finish(transfer, false);
            else
                readProperty(transfer);
        }
    } else if (type == XCB_PROPERTY_NOTIFY) {
        const auto *notify = reinterpret_cast<const xcb_property_notify_event_t *>(event);
        if (notify->state == XCB_PROPERTY_NEW_VALUE) {
            Incoming *transfer = m_incoming.value(notify->window);
            if (transfer && transfer->inPieces && notify->atom == m_atoms[Transfer])
                readProperty(transfer);
            return;
        }
        for (Outgoing *transfer : std::as_const(m_outgoing)) {
            if (transfer->inPieces && transfer->request.requestor == notify->window
                && transfer->request.property == notify->atom) {
                sendNextPiece(transfer);
                break;
            }
        }
    }
}

// Wayland to X11

//! X11 clients paste what the owner of the selection has, so be it, or nobody.
void XSelection::ownSelection()
{
    SelectionSource *selection = m_shared->selection();
    if (selection && selection == m_source)
        return;
    ++m_ownerChange;
    if (selection)
        xcb_set_selection_owner(m_connection, m_window, m_name, XCB_CURRENT_TIME);
    else if (m_ownedSince != XCB_CURRENT_TIME)
        xcb_set_selection_owner(m_connection, XCB_WINDOW_NONE, m_name, m_ownedSince);
    xcb_flush(m_connection);
}

void XSelection::notify(const Outgoing *transfer, xcb_atom_t property)
{
    xcb_selection_notify_event_t event = {};
    event.response_type = XCB_SELECTION_NOTIFY;
    event.time = transfer->request.time;
    event.requestor = transfer->request.requestor;
    event.selection = transfer->request.selection;
    event.target = transfer->request.target;
    event.property = property;
    xcb_send_event(m_connection, 0, transfer->request.requestor, XCB_EVENT_MASK_NO_EVENT,
                   reinterpret_cast<const char *>(&event));
    xcb_flush(m_connection);
}

void XSelection::handleRequest(const xcb_selection_request_event_t *event)
{
    auto *transfer = new Outgoing(this);
    m_outgoing.append(transfer);
    transfer->request = *event;
    // Clients older than ICCCM name no property and expect this one.
    if (transfer->request.property == XCB_ATOM_NONE)
        transfer->request.property = event->target;

    const bool answered = answer(transfer);
    if (answered && transfer->fd >= 0)
        return;
    notify(transfer, answered ? transfer->request.property : xcb_atom_t(XCB_ATOM_NONE));
    remove(transfer);
}

/*!
 * Answer a request, or start to: \a transfer has a pipe then. False refuses.
 */
bool XSelection::answer(Outgoing *transfer)
{
    const xcb_selection_request_event_t &request = transfer->request;
    SelectionSource *selection = m_shared->selection();
    if (!selection || selection == m_source || !m_x11HasKeyboard()
        || m_incoming.contains(request.requestor)) {
        return false;
    }

    const auto setAtoms = [&](xcb_atom_t type, const QList<quint32> &values) {
        xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, request.requestor, request.property, type, 32,
                            quint32(values.size()), values.constData());
        return true;
    };
    if (request.target == m_atoms[Timestamp])
        return setAtoms(XCB_ATOM_INTEGER, {m_ownedSince});

    const QStringList mimeTypes = selection->mimeTypes();
    const QString text = textType(selection);
    if (request.target == m_atoms[Targets]) {
        QList<quint32> targets{m_atoms[Targets], m_atoms[Timestamp]};
        if (!text.isEmpty())
            targets << m_atoms[Utf8String] << m_atoms[Text] << XCB_ATOM_STRING;
        // Toolkits offer X11's names on Wayland too; those are answered above.
        for (const QString &mimeType : mimeTypes) {
            if (mimeType.contains(u'/'))
                targets << intern(mimeType.toUtf8());
        }
        return setAtoms(XCB_ATOM_ATOM, targets);
    }

    QString mimeType;
    if (request.target == m_atoms[Utf8String] || request.target == m_atoms[Text] || request.target == XCB_ATOM_STRING) {
        mimeType = text;
        transfer->type = request.target == XCB_ATOM_STRING ? xcb_atom_t(XCB_ATOM_STRING) : m_atoms[Utf8String];
    } else {
        Reply<xcb_get_atom_name_reply_t> name(
                xcb_get_atom_name_reply(m_connection, xcb_get_atom_name(m_connection, request.target), nullptr));
        if (name)
            mimeType = QString::fromUtf8(xcb_get_atom_name_name(name.get()), xcb_get_atom_name_name_length(name.get()));
        transfer->type = request.target;
        if (!mimeType.contains(u'/'))
            return false;
    }
    if (!mimeTypes.contains(mimeType))
        return false;

    Reply<xcb_get_window_attributes_reply_t> attributes(xcb_get_window_attributes_reply(
            m_connection, xcb_get_window_attributes(m_connection, request.requestor), nullptr));
    int fds[2];
    if (!attributes || ::pipe2(fds, O_CLOEXEC) != 0)
        return false;
    transfer->eventMask = attributes->your_event_mask;
    transfer->fd = fds[0];
    // Only this end: the client may not expect its own not to block.
    setNonBlocking(fds[0]);
    transfer->notifier = std::make_unique<QSocketNotifier>(fds[0], QSocketNotifier::Read);
    connect(transfer->notifier.get(), &QSocketNotifier::activated, this, [this, transfer] {
        bool failed = false;
        transfer->stalled.start();
        if (readAvailable(transfer->fd, &transfer->data, &failed))
            return;
        transfer->notifier->setEnabled(false);
        if (failed) {
            notify(transfer, XCB_ATOM_NONE);
            remove(transfer);
        } else {
            deliver(transfer);
        }
    });
    transfer->stalled.setInterval(kStallTimeoutMs);
    connect(&transfer->stalled, &QTimer::timeout, this, [this, transfer] {
        if (!transfer->inPieces)
            notify(transfer, XCB_ATOM_NONE);
        remove(transfer);
    });
    transfer->stalled.start();
    selection->send(mimeType, fds[1]);
    return true;
}

//! All of the data is here: hand it over, or announce that it comes in pieces.
void XSelection::deliver(Outgoing *transfer)
{
    const xcb_selection_request_event_t &request = transfer->request;
    if (transfer->type == XCB_ATOM_STRING)
        transfer->data = QString::fromUtf8(transfer->data).toLatin1();

    if (transfer->data.size() <= kPieceSize) {
        xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, request.requestor, request.property, transfer->type, 8,
                            quint32(transfer->data.size()), transfer->data.constData());
        notify(transfer, request.property);
        remove(transfer);
        return;
    }

    // The requestor asks for each next piece by deleting the property.
    transfer->inPieces = true;
    const quint32 events = transfer->eventMask | XCB_EVENT_MASK_PROPERTY_CHANGE;
    xcb_change_window_attributes(m_connection, request.requestor, XCB_CW_EVENT_MASK, &events);
    const quint32 size = quint32(transfer->data.size());
    xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, request.requestor, request.property, m_atoms[Incr], 32, 1,
                        &size);
    notify(transfer, request.property);
}

void XSelection::sendNextPiece(Outgoing *transfer)
{
    // The last one is empty, and says so.
    const qsizetype size = std::min(kPieceSize, transfer->data.size() - transfer->sent);
    xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, transfer->request.requestor, transfer->request.property,
                        transfer->type, 8, quint32(size), transfer->data.constData() + transfer->sent);
    xcb_flush(m_connection);
    transfer->sent += size;
    transfer->stalled.start();
    if (size == 0)
        remove(transfer);
}

void XSelection::remove(Outgoing *transfer)
{
    m_outgoing.removeOne(transfer);
    if (transfer->notifier)
        transfer->notifier->setEnabled(false);
    transfer->stalled.stop();
    // Not now: this is often a signal of its own notifier or timer.
    transfer->deleteLater();
}

// X11 to Wayland

void XSelection::handleOwnerChange(xcb_window_t owner, xcb_timestamp_t time)
{
    // An owner that was asked for its targets no longer matters, even if this
    // is B.QS itself: the question may have ended up here.
    const quint32 change = ++m_ownerChange;
    m_ownedSince = owner == m_window ? time : xcb_timestamp_t(XCB_CURRENT_TIME);
    if (owner == m_window)
        return;
    if (owner == XCB_WINDOW_NONE) {
        // The X11 client has gone, or it gave the selection up.
        if (m_source && m_shared->selection() == m_source)
            m_shared->setSelection(nullptr);
        return;
    }
    request(m_atoms[Targets], [this, change](const QByteArray *targets) {
        if (targets && m_shared && change == m_ownerChange)
            offerTargets(*targets);
    });
}

//! \a targets is what an X11 client can convert its selection to, as atoms.
void XSelection::offerTargets(const QByteArray &targets)
{
    const auto *atoms = reinterpret_cast<const xcb_atom_t *>(targets.constData());
    const qsizetype count = targets.size() / qsizetype(sizeof(xcb_atom_t));
    std::vector<xcb_get_atom_name_cookie_t> cookies;
    for (qsizetype index = 0; index < count; ++index)
        cookies.push_back(xcb_get_atom_name(m_connection, atoms[index]));

    QList<Source::Type> types;
    const auto add = [&](const QString &mimeType, xcb_atom_t target) {
        if (std::none_of(types.cbegin(), types.cend(), [&](const auto &type) { return type.mimeType == mimeType; }))
            types.append({mimeType, target});
    };
    xcb_atom_t text = XCB_ATOM_NONE;
    for (qsizetype index = 0; index < count; ++index) {
        Reply<xcb_get_atom_name_reply_t> reply(xcb_get_atom_name_reply(m_connection, cookies[index], nullptr));
        if (!reply)
            continue;
        const QString name = QString::fromUtf8(xcb_get_atom_name_name(reply.get()),
                                               xcb_get_atom_name_name_length(reply.get()));
        if (name.contains(u'/'))
            add(name, atoms[index]);
        else if (atoms[index] == m_atoms[Utf8String] || (atoms[index] == XCB_ATOM_STRING && !text))
            text = atoms[index];
    }
    if (text) {
        add(kUtf8Text, text);
        add(kPlainText, text);
    }

    Source *source = types.isEmpty() ? nullptr : new Source(this, types);
    m_source = source;
    m_shared->setSelection(source);
}

/*!
 * Ask the X11 owner of the selection for it as \a target. \a received gets the
 * data, or nullptr if there is none.
 */
void XSelection::request(xcb_atom_t target, Received received)
{
    auto *transfer = new Incoming(this);
    transfer->received = std::move(received);
    transfer->window = xcb_generate_id(m_connection);
    m_incoming.insert(transfer->window, transfer);

    const quint32 events = XCB_EVENT_MASK_PROPERTY_CHANGE;
    xcb_create_window(m_connection, XCB_COPY_FROM_PARENT, transfer->window, m_screen->root, 0, 0, 1, 1, 0,
                      XCB_WINDOW_CLASS_INPUT_OUTPUT, m_screen->root_visual, XCB_CW_EVENT_MASK, &events);
    xcb_convert_selection(m_connection, transfer->window, m_name, target, m_atoms[Transfer],
                          XCB_CURRENT_TIME);
    xcb_flush(m_connection);

    transfer->stalled.setInterval(kStallTimeoutMs);
    connect(&transfer->stalled, &QTimer::timeout, this, [this, transfer] { finish(transfer, false); });
    transfer->stalled.start();
}

void XSelection::readProperty(Incoming *transfer)
{
    // Deleting it asks the owner for the next piece, if there are any.
    Reply<xcb_get_property_reply_t> reply(xcb_get_property_reply(
            m_connection,
            xcb_get_property(m_connection, 1, transfer->window, m_atoms[Transfer], XCB_GET_PROPERTY_TYPE_ANY, 0,
                             quint32(kMaximumSize / 4)),
            nullptr));
    if (!reply || reply->type == XCB_ATOM_NONE) {
        finish(transfer, false);
        return;
    }
    transfer->stalled.start();
    if (!transfer->inPieces && reply->type == m_atoms[Incr]) {
        transfer->inPieces = true;
        return;
    }
    const int size = xcb_get_property_value_length(reply.get());
    transfer->data.append(static_cast<const char *>(xcb_get_property_value(reply.get())), size);
    if (transfer->data.size() > kMaximumSize)
        finish(transfer, false);
    else if (!transfer->inPieces || size == 0)
        finish(transfer, true);
}

void XSelection::finish(Incoming *transfer, bool complete)
{
    m_incoming.remove(transfer->window);
    transfer->stalled.stop();
    xcb_destroy_window(m_connection, transfer->window);
    xcb_flush(m_connection);
    transfer->received(complete ? &transfer->data : nullptr);
    transfer->deleteLater();
}

void XSelection::fetch(xcb_atom_t target, int fd)
{
    request(target, [this, target, fd](const QByteArray *data) {
        if (!data) {
            ::close(fd);
            return;
        }
        // STRING is Latin-1, but many a small tool puts UTF-8 there.
        const bool latin1 = target == XCB_ATOM_STRING && !QUtf8StringView(*data).isValidUtf8();
        new PipeWriter(fd, latin1 ? QString::fromLatin1(*data).toUtf8() : *data, this);
    });
}

} // namespace bqs
