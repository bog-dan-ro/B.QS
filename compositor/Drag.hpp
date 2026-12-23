#pragma once

#include "compositor/Selection.hpp"

#include <QPointF>
#include <QPointer>
#include <QWaylandSurface>

namespace bqs {

//! What becomes of the original; the bits of wl_data_device_manager.dnd_action.
enum DragAction : uint {
    NoAction = 0,
    CopyAction = 1,
    MoveAction = 2,
    AskAction = 4,
    AllActions = CopyAction | MoveAction | AskAction,
};

//! What is dragged. cancel() says that the drag came to nothing.
class DragSource : public SelectionSource
{
    Q_OBJECT

public:
    using SelectionSource::SelectionSource;

    //! The actions the source allows.
    virtual uint actions() const = 0;
    //! The target would take \a mimeType, or nothing if that is empty.
    virtual void accepted(const QString &mimeType) = 0;
    //! \a action is what a drop would do now.
    virtual void setAction(uint action) = 0;
    virtual void dropPerformed() = 0;
    //! The target has all it wants. After a move the original may go.
    virtual void finish() = 0;

Q_SIGNALS:
    void actionsChanged();
};

//! A surface with a drag over it, for as long as it stays there.
class DragTarget : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

    virtual void move(const QPointF &position) = 0;
    virtual void leave() = 0;
    //! After this it takes the data, and says finished() when it has it.
    virtual void drop() = 0;
    virtual void setAction(uint action) = 0;
    //! The source and the user leave it \a actions, and would rather have \a action.
    virtual void suggest(uint action, uint actions) { Q_UNUSED(action); Q_UNUSED(actions); }

    //! The type it would take, empty for none.
    virtual QString mimeType() const = 0;
    virtual uint actions() const = 0;
    virtual uint preferredAction() const = 0;

Q_SIGNALS:
    //! Any of the above has changed.
    void answered();
    //! Nothing more will come: it is done with the data, or did not want it after all.
    void finished(bool taken);
};

/*!
 * One drag and drop operation.
 *
 * It follows the pointer until it is dropped or cancelled, and then lives on
 * while the target takes the data. Whoever drives it says what is under the
 * pointer; Drag has source and target agree on what a drop would do.
 */
class Drag final : public QObject
{
    Q_OBJECT

public:
    //! Without a \a source it is the business of \a client alone.
    Drag(DragSource *source, wl_client *client, QWaylandSurface *icon, QObject *parent);

    DragSource *source() const { return m_source; }
    wl_client *client() const { return m_client; }
    //! The picture that goes with the pointer, if any.
    QWaylandSurface *icon() const { return m_icon; }

    //! True if a surface of \a client may be told of the drag.
    bool concerns(const wl_client *client) const { return m_source || client == m_client; }

    //! The surface under the pointer.
    QWaylandSurface *surface() const { return m_surface; }
    //! \a surface, which has \a target for the drag, is under the pointer now. Both may be null.
    void enter(QWaylandSurface *surface, DragTarget *target);
    void move(const QPointF &position);
    //! Shift asks for a move and Control for a copy.
    void setModifiers(Qt::KeyboardModifiers modifiers);
    //! The user wants it to be \a action, if both sides can do that.
    void want(uint action);

    //! Drop it where it is. False if nobody there takes it; then it is not over yet.
    bool drop();
    void cancel();
    //! Stop following the pointer without a word to the source.
    void end();

Q_SIGNALS:
    //! It no longer follows the pointer.
    void ended();

private:
    void update();
    void targetFinished(bool taken);

    QPointer<DragSource> m_source;
    wl_client *m_client;
    QPointer<QWaylandSurface> m_icon;
    QPointer<QWaylandSurface> m_surface;
    //! A child: it goes with the drag.
    DragTarget *m_target = nullptr;
    QString m_mimeType;
    uint m_action = NoAction;
    uint m_wantedAction = NoAction;
    bool m_ended = false;
    bool m_asking = false;
};

} // namespace bqs
