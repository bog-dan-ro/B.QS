#include "compositor/XSelection.hpp"

#include "compositor/Selection.hpp"

#include <utility>

namespace bqs {

//! What an X11 client has selected.
class XSelection::Source final : public SelectionSource
{
public:
    Source(XSelection *selection, const QList<Type> &types)
        : SelectionSource(selection), m_selection(selection), m_types(types)
    {
    }

    QStringList mimeTypes() const override { return mimeTypesOf(m_types); }
    void send(const QString &mimeType, int fd) override { m_selection->send(m_types, mimeType, fd); }
    void cancel() override { deleteLater(); }

private:
    XSelection *m_selection;
    QList<Type> m_types;
};

XSelection::XSelection(xcb_connection_t *connection, xcb_screen_t *screen, const QByteArray &name, Selection *shared,
                       std::function<bool()> x11HasKeyboard, QObject *parent)
    : XTransfer(connection, screen, name, parent), m_shared(shared), m_x11HasKeyboard(std::move(x11HasKeyboard))
{
    if (!window())
        return;
    connect(shared, &Selection::selectionChanged, this, &XSelection::ownSelection);
    ownSelection();
}

SelectionSource *XSelection::offered() const
{
    SelectionSource *selection = m_shared ? m_shared->selection() : nullptr;
    return selection != m_source && m_x11HasKeyboard() ? selection : nullptr;
}

//! X11 clients paste what the owner of the selection has, so be it, or nobody.
void XSelection::ownSelection()
{
    SelectionSource *selection = m_shared->selection();
    if (selection && selection == m_source)
        return;
    ++m_ownerChange;
    if (selection)
        own();
    else
        disown();
}

void XSelection::ownerChanged(xcb_window_t owner)
{
    // An owner that was asked for its targets no longer matters, even if this
    // is B.QS itself: the question may have ended up here.
    const quint32 change = ++m_ownerChange;
    if (owner == window() || !m_shared)
        return;
    if (owner == XCB_WINDOW_NONE) {
        // The X11 client has gone, or it gave the selection up.
        if (m_source && m_shared->selection() == m_source)
            m_shared->setSelection(nullptr);
        return;
    }
    request(atom(Targets), [this, change](const QByteArray *targets) {
        if (targets && m_shared && change == m_ownerChange)
            offerTargets(*targets);
    });
}

//! \a targets is what an X11 client can convert its selection to, as atoms.
void XSelection::offerTargets(const QByteArray &targets)
{
    const auto *atoms = reinterpret_cast<const xcb_atom_t *>(targets.constData());
    const QList<Type> types = typesOf({atoms, atoms + targets.size() / qsizetype(sizeof(xcb_atom_t))});
    Source *source = types.isEmpty() ? nullptr : new Source(this, types);
    m_source = source;
    m_shared->setSelection(source);
}

} // namespace bqs
