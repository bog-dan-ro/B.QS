#pragma once

#include <QWaylandKeyboard>

struct wl_client;

namespace bqs {

/*!
 * The seat's keyboard, heard by every wl_keyboard the focused client has.
 *
 * QtWayland remembers one focused resource, the client's newest, and sends
 * enter, leave, key and modifiers to it alone - unlike QWaylandPointer, which
 * sends to all of them. A client may bind more than one: in Firefox GDK has a
 * keyboard and the browser binds a second, so GDK, which does the typing, was
 * never sent a key. Qt still serves the resource it picked; this class serves
 * the others.
 */
class SeatKeyboard final : public QWaylandKeyboard
{
public:
    using QWaylandKeyboard::QWaylandKeyboard;

    void setFocus(QWaylandSurface *surface) override;
    void sendKeyModifiers(QWaylandClient *client, uint32_t serial) override;
    void sendKeyPressEvent(uint code) override;
    void sendKeyReleaseEvent(uint code) override;

    //! Pass on a modifier change Qt has already sent to its own resource.
    void syncModifiers();
    //! The same once Qt's own key handling, which runs after B.QS's, is done.
    void queueModifierSync();

private:
    struct Modifiers
    {
        uint32_t depressed = 0;
        uint32_t latched = 0;
        uint32_t locked = 0;
        uint32_t group = 0;
        bool operator==(const Modifiers &) const = default;
    };
    Modifiers currentModifiers() const;
    void sendKey(uint code, uint32_t state);
    template <typename Send>
    void forOtherResources(wl_client *client, Send send);

    Modifiers m_modifiers;
};

} // namespace bqs
