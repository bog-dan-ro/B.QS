#pragma once

#include "compositor/XTransfer.hpp"

#include <QPoint>
#include <QPointer>
#include <QTimer>

#include <array>

struct wl_client;

namespace bqs {

class Drag;
class DragSource;
class DragTarget;

/*!
 * Drag and drop between X11 and Wayland applications: XDND, as either side.
 *
 * An X11 window with a drag from a Wayland client over it is a DragTarget, and
 * hears of it as from any X11 client. It may read what is dragged only then, or
 * after the drop, until it is done.
 *
 * An X11 client finds what is under the pointer by itself, and looks only for
 * X11 windows. While it drags, a window that is never drawn stands in for all
 * that is not one. What the client tells that window goes to the Wayland
 * surface under the pointer. Between X11 windows B.QS has no part in it.
 */
class XDrag final : public XTransfer
{
    Q_OBJECT

public:
    //! \a x11Client is Xwayland.
    XDrag(xcb_connection_t *connection, xcb_screen_t *screen, wl_client *x11Client, QObject *parent = nullptr);
    ~XDrag() override;

    void handleEvent(const xcb_generic_event_t *event) override;

    //! \a window, at \a origin, as target for \a source; null if it takes no drops.
    DragTarget *enter(DragSource *source, xcb_window_t window, const QPoint &origin);

    //! The drag of an X11 client is over \a window now, or over none. True if it is for a Wayland surface to take.
    bool move(xcb_window_t window);
    //! The button was released. The X11 client says what comes of it.
    void release();

Q_SIGNALS:
    //! An X11 client has begun to drag something, if it has the pointer. cancel() \a drag if not.
    void dragRequested(Drag *drag);
    //! The answer of move() is another one now.
    void changed();

protected:
    SelectionSource *offered() const override;
    void ownerChanged(xcb_window_t owner) override;

private:
    class Source;
    class Target;

    enum XdndAtom {
        XdndAware, XdndTypeList, XdndEnter, XdndPosition, XdndStatus, XdndLeave, XdndDrop, XdndFinished,
        XdndActionList, XdndActionCopy, XdndActionMove, XdndActionAsk, XdndAtomCount,
    };
    using Message = std::array<quint32, 5>;

    void sendMessage(xcb_window_t window, XdndAtom type, const Message &data) const;
    void setAtoms(XdndAtom property, const QList<quint32> &atoms) const;
    QList<quint32> readProperty(xcb_window_t window, XdndAtom property) const;
    uint actionOf(xcb_atom_t atom) const;
    xcb_atom_t atomOf(uint action) const;
    void handleSourceMessage(const xcb_client_message_event_t *event);
    void setProxyShown(bool shown);

    xcb_atom_t m_xdnd[XdndAtomCount] = {};
    wl_client *m_x11Client;

    // Wayland to X11.
    QPointer<Target> m_target;

    // X11 to Wayland.
    xcb_window_t m_proxy = XCB_WINDOW_NONE;
    bool m_proxyShown = false;
    //! The X11 window last brought to the top, for the client to find it.
    xcb_window_t m_raised = XCB_WINDOW_NONE;
    QPointer<Source> m_source;
    QPointer<Drag> m_drag;
    //! Runs once the button is released, for a client that never says what comes of it.
    QTimer m_released;
};

} // namespace bqs
