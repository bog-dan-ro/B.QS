#pragma once

#include <QObject>
#include <QStringList>

struct wl_client;
class QWaylandSeat;

namespace bqs {

//! Something that can be pasted or dropped, whoever has the data.
class SelectionSource : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

    virtual QStringList mimeTypes() const = 0;
    //! Write the data as \a mimeType to \a fd and close it, now or later.
    virtual void send(const QString &mimeType, int fd) = 0;
    //! Another selection took the place of this one, or a drag came to nothing.
    virtual void cancel() = 0;
};

/*!
 * What there is to paste: the clipboard, or what a middle click pastes.
 *
 * Only the client with the keyboard gets to see it. It is told when it gets the
 * keyboard, and of every change while it has it.
 */
class Selection : public QObject
{
    Q_OBJECT

public:
    explicit Selection(QWaylandSeat *seat);
    ~Selection() override;

    SelectionSource *selection() const { return m_selection; }
    void setSelection(SelectionSource *source);

Q_SIGNALS:
    void selectionChanged();

protected:
    //! Tell every device \a client has what the selection is, or that there is none.
    virtual void sendSelection(wl_client *client) = 0;
    bool hasKeyboard(wl_client *client) const;

private:
    void publish();

    QWaylandSeat *m_seat;
    SelectionSource *m_selection = nullptr;
};

} // namespace bqs
