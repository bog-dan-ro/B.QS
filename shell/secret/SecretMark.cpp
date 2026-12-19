#include "shell/secret/SecretMark.hpp"

#include <QCoreApplication>
#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>
#include <QtMath>

namespace bqs::shell {

namespace {

struct Colour
{
    QRgb rgb;
    const char *name;
};

// Far apart in hue and readable on the panel grey.
constexpr Colour kPalette[SecretMark::kColours] = {
    { 0xd62728, QT_TRANSLATE_NOOP("SecretMark", "red") },       { 0xff7f0e, QT_TRANSLATE_NOOP("SecretMark", "orange") },
    { 0xc9a800, QT_TRANSLATE_NOOP("SecretMark", "yellow") },    { 0x2ca02c, QT_TRANSLATE_NOOP("SecretMark", "green") },
    { 0x17a6b8, QT_TRANSLATE_NOOP("SecretMark", "turquoise") }, { 0x1f5fd6, QT_TRANSLATE_NOOP("SecretMark", "blue") },
    { 0x8c4fc4, QT_TRANSLATE_NOOP("SecretMark", "purple") },    { 0xe0479e, QT_TRANSLATE_NOOP("SecretMark", "pink") },
};

constexpr const char *kShapeNames[SecretMark::kShapes] = {
    QT_TRANSLATE_NOOP("SecretMark", "circle"),   QT_TRANSLATE_NOOP("SecretMark", "square"),
    QT_TRANSLATE_NOOP("SecretMark", "triangle"), QT_TRANSLATE_NOOP("SecretMark", "diamond"),
    QT_TRANSLATE_NOOP("SecretMark", "star"),     QT_TRANSLATE_NOOP("SecretMark", "cross"),
    QT_TRANSLATE_NOOP("SecretMark", "hexagon"),  QT_TRANSLATE_NOOP("SecretMark", "drop"),
};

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

SecretMark SecretMark::random()
{
    QRandomGenerator *random = QRandomGenerator::system();
    return { int(random->bounded(kShapes)), int(random->bounded(kColours)) };
}

QColor SecretMark::color() const
{
    return QColor::fromRgb(kPalette[colour % kColours].rgb);
}

QString SecretMark::description() const
{
    //: The session's B.Secret mark in words: "a <colour> <shape>"
    return QCoreApplication::translate("SecretMark", "a %1 %2")
            .arg(QCoreApplication::translate("SecretMark", kPalette[colour % kColours].name),
                 QCoreApplication::translate("SecretMark", kShapeNames[shape % kShapes]));
}

void paintSecretMark(QPainter &painter, const QRectF &box, const SecretMark &mark)
{
    const qreal side = qMin(box.width(), box.height());
    const QRectF b(box.center() - QPointF(side / 2, side / 2), QSizeF(side, side));
    const QRectF s = b.adjusted(1, 1, -1, -1);
    QPainterPath path;
    switch (mark.shape % SecretMark::kShapes) {
    case 0:
        path.addEllipse(s);
        break;
    case 1:
        path.addRect(s.adjusted(1, 1, -1, -1));
        break;
    case 2:
        path.addPolygon(regular(s, 3, -90));
        break;
    case 3:
        path.addPolygon(regular(s, 4, -90));
        break;
    case 4: {
        QPolygonF star;
        for (int i = 0; i < 10; ++i) {
            const qreal r = (i % 2 ? 0.42 : 1.0) * s.width() / 2;
            const qreal a = qDegreesToRadians(-90.0 + 36.0 * i);
            star << s.center() + QPointF(r * qCos(a), r * qSin(a));
        }
        path.addPolygon(star);
        break;
    }
    case 5: {
        const qreal t = s.width() / 3;
        path.addRect(QRectF(s.left() + t, s.top(), t, s.height()));
        path.addRect(QRectF(s.left(), s.top() + t, s.width(), t));
        path = path.simplified();
        break;
    }
    case 6:
        path.addPolygon(regular(s, 6, 0));
        break;
    default:
        path.moveTo(s.center().x(), s.top());
        path.cubicTo(s.right(), s.center().y(), s.right(), s.bottom(), s.center().x(), s.bottom());
        path.cubicTo(s.left(), s.bottom(), s.left(), s.center().y(), s.center().x(), s.top());
        break;
    }
    path.closeSubpath();
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(mark.color().darker(170), 1.2));
    painter.setBrush(mark.color());
    painter.drawPath(path);
    painter.restore();
}

SecretMarkApplet::SecretMarkApplet(const SecretMark &mark, QWidget *parent) : DeskbarApplet(parent), m_mark(mark)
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
