#pragma once

#include "compositor/XTransfer.hpp"

#include <QPointer>

namespace bqs {

class Selection;

/*!
 * A selection that X11 and Wayland applications share: the clipboard, which is
 * CLIPBOARD to X11, or what a middle click pastes, which is PRIMARY.
 *
 * Wayland shows a selection to the client with the keyboard and to nobody
 * else. X11 has no such rule, so B.QS keeps it: requests are answered only
 * while an X11 window has the keyboard.
 */
class XSelection final : public XTransfer
{
    Q_OBJECT

public:
    //! \a shared is known to X11 as \a name.
    XSelection(xcb_connection_t *connection, xcb_screen_t *screen, const QByteArray &name, Selection *shared,
               std::function<bool()> x11HasKeyboard, QObject *parent = nullptr);

protected:
    SelectionSource *offered() const override;
    void ownerChanged(xcb_window_t owner) override;

private:
    class Source;

    void ownSelection();
    void offerTargets(const QByteArray &targets);

    QPointer<Selection> m_shared;
    std::function<bool()> m_x11HasKeyboard;
    //! What an X11 client has selected, while that is the selection.
    QPointer<SelectionSource> m_source;
    //! Tells the answer of an earlier owner from that of the present one.
    quint32 m_ownerChange = 0;
};

} // namespace bqs
