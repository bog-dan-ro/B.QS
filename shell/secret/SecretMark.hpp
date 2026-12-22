#pragma once

#include "shell/deskbar/applets/DeskbarApplet.hpp"

#include "session/Mark.hpp" // BSecret::Session

#include <QRectF>

class QPainter;

namespace bqs::shell {

/*!
 * B.Secret's mark for this session (B.Secret handoff 05, A8): a shape and a colour B.QS picks at random
 * when it starts. B.QS draws it in the Deskbar and in every B.Secret prompt, and never in another
 * program's question. No client can learn it: B.QS offers clients no screen capture and its own
 * screenshots leave the mark out. So a look-alike prompt - even a fullscreen client that draws a
 * fake Deskbar - cannot show the right one.
 */
void paintSecretMark(QPainter &painter, const QRectF &box, const bsecret::session::Mark &mark);

//! The mark in the Deskbar's tray.
class SecretMarkApplet final : public DeskbarApplet
{
    Q_OBJECT

public:
    SecretMarkApplet(const bsecret::session::Mark &mark, QWidget *parent = nullptr);

    //! While a screenshot is taken the mark is not drawn.
    void setMarkHidden(bool hidden);
    bool isMarkHidden() const { return m_hidden; }
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    bsecret::session::Mark m_mark;
    bool m_hidden = false;
};

} // namespace bqs::shell
