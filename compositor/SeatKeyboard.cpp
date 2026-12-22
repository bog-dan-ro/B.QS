#include "compositor/SeatKeyboard.hpp"

#include <QWaylandClient>
#include <QWaylandCompositor>
#include <QWaylandSurface>

#include <QtWaylandCompositor/private/qwaylandkeyboard_p.h>

namespace bqs {

namespace {

//! Qt's scan codes are XKB's, which are evdev's - and so Wayland's - plus this.
constexpr uint kXkbKeycodeOffset = 8;

} // namespace

/*!
 * Call \a send for each keyboard of \a client that Qt does not serve.
 *
 * Qt's own is private, but it is always the client's newest: that is what Qt
 * picks on a focus change, and a keyboard bound under focus replaces it. Once
 * the client releases it Qt has none, and focusClient() says so.
 */
template <typename Send>
void SeatKeyboard::forOtherResources(wl_client *client, Send send)
{
    auto *d = QWaylandKeyboardPrivate::get(this);
    const auto *served = focusClient() ? d->resourceMap().value(client) : nullptr;
    const auto resources = d->resourceMap().values(client);
    for (auto *resource : resources) {
        if (resource != served)
            send(d, resource);
    }
}

SeatKeyboard::Modifiers SeatKeyboard::currentModifiers() const
{
    xkb_state *state = QWaylandKeyboardPrivate::get(const_cast<SeatKeyboard *>(this))->xkbState();
    if (!state)
        return {};
    return {xkb_state_serialize_mods(state, XKB_STATE_MODS_DEPRESSED),
            xkb_state_serialize_mods(state, XKB_STATE_MODS_LATCHED),
            xkb_state_serialize_mods(state, XKB_STATE_MODS_LOCKED),
            xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE)};
}

void SeatKeyboard::setFocus(QWaylandSurface *surface)
{
    if (surface && surface->isCursorSurface())
        surface = nullptr;
    QWaylandSurface *previous = focus();
    if (previous && previous != surface) {
        const uint32_t serial = compositor()->nextSerial();
        forOtherResources(previous->waylandClient(), [&](auto *d, auto *resource) {
            d->send_leave(resource->handle, serial, previous->resource());
        });
    }

    QWaylandKeyboard::setFocus(surface);

    // Entering carries the modifiers, so everyone is up to date after it.
    m_modifiers = currentModifiers();
    if (surface && previous != surface) {
        forOtherResources(surface->waylandClient(),
                          [&](auto *d, auto *resource) { d->sendEnter(surface, resource); });
    }
}

void SeatKeyboard::sendKeyModifiers(QWaylandClient *client, uint32_t serial)
{
    const Modifiers modifiers = currentModifiers();
    auto *d = QWaylandKeyboardPrivate::get(this);
    const auto resources = d->resourceMap().values(client->client());
    for (auto *resource : resources) {
        d->send_modifiers(resource->handle, serial, modifiers.depressed, modifiers.latched, modifiers.locked,
                          modifiers.group);
    }
}

void SeatKeyboard::syncModifiers()
{
    const Modifiers modifiers = currentModifiers();
    if (modifiers == m_modifiers)
        return;
    m_modifiers = modifiers;
    if (!focus())
        return;
    const uint32_t serial = compositor()->nextSerial();
    forOtherResources(focus()->waylandClient(), [&](auto *d, auto *resource) {
        d->send_modifiers(resource->handle, serial, modifiers.depressed, modifiers.latched, modifiers.locked,
                          modifiers.group);
    });
}

void SeatKeyboard::queueModifierSync()
{
    QMetaObject::invokeMethod(this, [this] { syncModifiers(); }, Qt::QueuedConnection);
}

void SeatKeyboard::sendKeyPressEvent(uint code)
{
    sendKey(code, WL_KEYBOARD_KEY_STATE_PRESSED);
}

void SeatKeyboard::sendKeyReleaseEvent(uint code)
{
    sendKey(code, WL_KEYBOARD_KEY_STATE_RELEASED);
}

void SeatKeyboard::sendKey(uint code, uint32_t state)
{
    if (!focus() || code < kXkbKeycodeOffset)
        return;
    // Nested, a modifier Qt noted after the previous key may still be queued.
    syncModifiers();
    auto *d = QWaylandKeyboardPrivate::get(this);
    const uint32_t time = compositor()->currentTimeMsecs();
    const uint32_t serial = compositor()->nextSerial();
    const auto resources = d->resourceMap().values(focus()->waylandClient());
    for (auto *resource : resources)
        d->send_key(resource->handle, serial, time, code - kXkbKeycodeOffset, state);
}

} // namespace bqs
