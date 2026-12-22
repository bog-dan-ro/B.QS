#include "shell/secret/SecretMark.hpp"

#include <QColor>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

namespace bqs::shell {

using bsecret::session::Mark;

namespace {

QPolygonF regular(const QRectF &box, int corners, qreal startDegrees)
{
    QPolygonF polygon;
    const QPointF c = box.center();
    const qreal r = box.width() / 2;
    for (int i = 0; i < corners; ++i) {
        const qreal a = qDegreesToRadians(startDegrees + 360.0 * i / corners);
        polygon << c + QPointF(r * qCos(a), r * qSin(a));
    }
    return polygon;
}

} // namespace

void paintSecretMark(QPainter &painter, const QRectF &box, const Mark &mark)
{
    const qreal side = qMin(box.width(), box.height());
    const QRectF b(box.center() - QPointF(side / 2, side / 2), QSizeF(side, side));
    const QRectF s = b.adjusted(1, 1, -1, -1);
    QPainterPath path;
    switch (Mark::Shape(mark.shape % Mark::kShapes)) {
    case Mark::Circle:
        path.addEllipse(s);
        break;
    case Mark::Square:
        path.addRect(s.adjusted(1, 1, -1, -1));
        break;
    case Mark::Triangle:
        path.addPolygon(regular(s, 3, -90));
        break;
    case Mark::Diamond:
        path.addPolygon(regular(s, 4, -90));
        break;
    case Mark::Star: {
        QPolygonF star;
        for (int i = 0; i < 10; ++i) {
            const qreal r = (i % 2 ? 0.42 : 1.0) * s.width() / 2;
            const qreal a = qDegreesToRadians(-90.0 + 36.0 * i);
            star << s.center() + QPointF(r * qCos(a), r * qSin(a));
        }
        path.addPolygon(star);
        break;
    }
    case Mark::Cross: {
        const qreal t = s.width() / 3;
        path.addRect(QRectF(s.left() + t, s.top(), t, s.height()));
        path.addRect(QRectF(s.left(), s.top() + t, s.width(), t));
        path = path.simplified();
        break;
    }
    case Mark::Hexagon:
        path.addPolygon(regular(s, 6, 0));
        break;
    case Mark::Drop:
        path.moveTo(s.center().x(), s.top());
        path.cubicTo(s.right(), s.center().y(), s.right(), s.bottom(), s.center().x(), s.bottom());
        path.cubicTo(s.left(), s.bottom(), s.left(), s.center().y(), s.center().x(), s.top());
        break;
    }
    path.closeSubpath();
    const QColor colour = QColor::fromRgb(mark.rgb());
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(colour.darker(170), 1.2));
    painter.setBrush(colour);
    painter.drawPath(path);
    painter.restore();
}

SecretMarkApplet::SecretMarkApplet(const Mark &mark, QWidget *parent) : DeskbarApplet(parent), m_mark(mark)
{
    setObjectName(QStringLiteral("secretMarkApplet"));
    setFixedSize(sizeHint());
    setToolTip(tr("B.Secret's mark for this session, %1. B.Secret's own prompts show the same mark; "
                  "a prompt without it does not come from B.Secret.")
                       .arg(m_mark.description()));
}

void SecretMarkApplet::setMarkHidden(bool hidden)
{
    if (m_hidden == hidden)
        return;
    m_hidden = hidden;
    update();
}

QSize SecretMarkApplet::sizeHint() const
{
    return QSize(18, 20);
}

void SecretMarkApplet::paintEvent(QPaintEvent *)
{
    if (m_hidden)
        return;
    QPainter painter(this);
    paintSecretMark(painter, QRectF(rect()).adjusted(2, 3, -2, -3), m_mark);
}

} // namespace bqs::shell
