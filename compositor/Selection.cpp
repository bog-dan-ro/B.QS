#include "compositor/Selection.hpp"

#include <QWaylandSeat>
#include <QWaylandSurface>

#include <utility>

namespace bqs {

Selection::Selection(QWaylandSeat *seat) : m_seat(seat)
{
    connect(seat, &QWaylandSeat::keyboardFocusChanged, this, &Selection::publish);
}

Selection::~Selection()
{
    if (m_selection)
        disconnect(m_selection, nullptr, this, nullptr);
}

/*!
 * Offer \a source, or nothing.
 *
 * For one copy GTK 3 sets the selection twice, with the same source. That is no
 * change: cancelling the source it replaces, as QtWayland does, would cancel
 * this very one, GTK would destroy it, and the copy would be lost.
 */
void Selection::setSelection(SelectionSource *source)
{
    if (source == m_selection)
        return;

    if (SelectionSource *previous = std::exchange(m_selection, source)) {
        disconnect(previous, nullptr, this, nullptr);
        previous->cancel();
    }
    if (source) {
        connect(source, &QObject::destroyed, this, [this] {
            m_selection = nullptr;
            publish();
            emit selectionChanged();
        });
    }
    publish();
    emit selectionChanged();
}

bool Selection::hasKeyboard(wl_client *client) const
{
    const QWaylandSurface *focus = m_seat->keyboardFocus();
    return focus && focus->waylandClient() == client;
}

void Selection::publish()
{
    if (const QWaylandSurface *focus = m_seat->keyboardFocus())
        sendSelection(focus->waylandClient());
}

} // namespace bqs
