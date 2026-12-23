#include "compositor/Drag.hpp"

#include <QWaylandSurface>

#include <utility>

namespace bqs {

namespace {

//! The first of \a actions, in the order of the bits.
uint firstAction(uint actions)
{
    return actions & (~actions + 1);
}

} // namespace

Drag::Drag(DragSource *source, wl_client *client, QWaylandSurface *icon, QObject *parent)
    : QObject(parent), m_source(source), m_client(client), m_icon(icon)
{
    if (source) {
        connect(source, &DragSource::actionsChanged, this, &Drag::update);
        // Its client has gone, or thought better of it.
        connect(source, &QObject::destroyed, this, [this] {
            if (m_ended)
                deleteLater();
            else
                end();
        });
    }
}

void Drag::enter(QWaylandSurface *surface, DragTarget *target)
{
    if (DragTarget *previous = std::exchange(m_target, target)) {
        disconnect(previous, nullptr, this, nullptr);
        previous->leave();
        delete previous;
    }
    if (m_surface)
        disconnect(m_surface, nullptr, this, nullptr);
    m_surface = surface;
    if (surface)
        connect(surface, &QWaylandSurface::surfaceDestroyed, this, [this] { enter(nullptr, nullptr); });
    if (target) {
        target->setParent(this);
        connect(target, &DragTarget::answered, this, &Drag::update);
        connect(target, &DragTarget::finished, this, &Drag::targetFinished);
    }
    update();
}

void Drag::move(const QPointF &position)
{
    if (m_target)
        m_target->move(position);
}

void Drag::setModifiers(Qt::KeyboardModifiers modifiers)
{
    want(modifiers.testFlag(Qt::ShiftModifier) ? MoveAction
         : modifiers.testFlag(Qt::ControlModifier) ? CopyAction : NoAction);
}

void Drag::want(uint action)
{
    m_wantedAction = action;
    if (!m_ended)
        update();
}

/*!
 * Agree on what a drop would do, and tell both sides when that has changed.
 *
 * It is what the user asks for, or else what the target prefers, or else the
 * first in the order of the bits - of the actions that both can do. A drop
 * settles it, whatever GTK says after that, except that the target of an "ask"
 * then asks the user and tells the answer by what it prefers.
 */
void Drag::update()
{
    if (!m_source)
        return;

    const QString mimeType = m_target ? m_target->mimeType() : QString();
    if (mimeType != m_mimeType) {
        m_mimeType = mimeType;
        m_source->accepted(mimeType);
    }

    if (m_ended && !m_asking)
        return;
    if (m_target && !m_ended) {
        const uint wanted = m_source->actions() & m_wantedAction;
        const uint actions = wanted ? wanted : m_source->actions();
        m_target->suggest(firstAction(actions), actions);
    }
    const uint possible = m_target ? m_source->actions() & m_target->actions() : uint(NoAction);
    uint action = firstAction(possible);
    if (!m_ended && (possible & m_wantedAction))
        action = m_wantedAction;
    else if (m_target && (possible & m_target->preferredAction()))
        action = m_target->preferredAction();
    if (action == m_action)
        return;
    m_action = action;
    m_source->setAction(action);
    if (m_target)
        m_target->setAction(action);
}

bool Drag::drop()
{
    if (!m_target || (m_source && (m_mimeType.isEmpty() || m_action == NoAction)))
        return false;

    m_ended = true;
    m_asking = m_action == AskAction;
    if (m_surface)
        disconnect(m_surface, nullptr, this, nullptr);
    m_target->drop();
    if (m_source)
        m_source->dropPerformed();
    else
        deleteLater();
    emit ended();
    return true;
}

void Drag::targetFinished(bool taken)
{
    if (!m_ended)
        return;
    if (m_source && taken && !m_mimeType.isEmpty() && (m_action == CopyAction || m_action == MoveAction))
        m_source->finish();
    else if (m_source)
        m_source->cancel();
    deleteLater();
}

void Drag::cancel()
{
    const QPointer<DragSource> source = m_source;
    end();
    if (source)
        source->cancel();
}

void Drag::end()
{
    if (m_ended)
        return;
    m_ended = true;
    // The source is not told what it no longer needs to know.
    m_source = nullptr;
    enter(nullptr, nullptr);
    deleteLater();
    emit ended();
}

} // namespace bqs
