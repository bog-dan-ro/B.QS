#include "shell/audio/AudioIcon.hpp"

#include <QPixmap>
#include <QPolygonF>

namespace bqs::shell {

void AudioIcon::paintSpeaker(QPainter *painter, const QRect &rect, qreal volume, bool muted, const QColor &color)
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    const qreal cx = rect.center().x();
    const qreal cy = rect.center().y();
    const qreal s = qMin(rect.width(), rect.height()) / 16.0;
    const QColor c = color.isValid() ? color : QColor(30, 30, 30);

    // Magnet base
    const QRectF baseRect(cx - 5.5 * s, cy - 2.5 * s, 3.0 * s, 5.0 * s);
    // Horn polygon
    const QPolygonF horn({
        QPointF(cx - 2.5 * s, cy - 2.5 * s),
        QPointF(cx + 0.5 * s, cy - 5.5 * s),
        QPointF(cx + 0.5 * s, cy + 5.5 * s),
        QPointF(cx - 2.5 * s, cy + 2.5 * s)
    });

    painter->setPen(Qt::NoPen);
    painter->setBrush(c);
    painter->drawRect(baseRect);
    painter->drawPolygon(horn);

    if (muted) {
        const QColor redColor(220, 40, 40);
        painter->setPen(QPen(redColor, qMax(1.5, 1.8 * s), Qt::SolidLine, Qt::RoundCap));
        painter->drawLine(QPointF(cx + 2.0 * s, cy - 3.0 * s), QPointF(cx + 6.5 * s, cy + 3.0 * s));
        painter->drawLine(QPointF(cx + 6.5 * s, cy - 3.0 * s), QPointF(cx + 2.0 * s, cy + 3.0 * s));
    } else {
        painter->setPen(QPen(c, qMax(1.2, 1.4 * s), Qt::SolidLine, Qt::RoundCap));
        painter->setBrush(Qt::NoBrush);

        if (volume > 0.01) {
            const QRectF arc1(cx - 1.5 * s, cy - 3.0 * s, 6.0 * s, 6.0 * s);
            painter->drawArc(arc1, -45 * 16, 90 * 16);
        }
        if (volume > 0.33) {
            const QRectF arc2(cx - 3.5 * s, cy - 5.0 * s, 10.0 * s, 10.0 * s);
            painter->drawArc(arc2, -45 * 16, 90 * 16);
        }
        if (volume > 0.66) {
            const QRectF arc3(cx - 5.5 * s, cy - 7.0 * s, 14.0 * s, 14.0 * s);
            painter->drawArc(arc3, -45 * 16, 90 * 16);
        }
    }

    painter->restore();
}

void AudioIcon::paintMicrophone(QPainter *painter, const QRect &rect, bool muted, const QColor &color)
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    const qreal cx = rect.center().x();
    const qreal cy = rect.center().y();
    const qreal s = qMin(rect.width(), rect.height()) / 16.0;
    const QColor c = color.isValid() ? color : QColor(30, 30, 30);

    // Microphone capsule
    const QRectF capsule(cx - 2.0 * s, cy - 5.5 * s, 4.0 * s, 7.0 * s);
    painter->setPen(Qt::NoPen);
    painter->setBrush(c);
    painter->drawRoundedRect(capsule, 2.0 * s, 2.0 * s);

    // Cradle around bottom
    painter->setPen(QPen(c, qMax(1.2, 1.4 * s), Qt::SolidLine, Qt::RoundCap));
    painter->setBrush(Qt::NoBrush);
    const QRectF cradle(cx - 3.5 * s, cy - 3.5 * s, 7.0 * s, 6.5 * s);
    painter->drawArc(cradle, 180 * 16, 180 * 16);

    // Stem and base
    painter->drawLine(QPointF(cx, cy + 3.0 * s), QPointF(cx, cy + 5.5 * s));
    painter->drawLine(QPointF(cx - 3.0 * s, cy + 5.5 * s), QPointF(cx + 3.0 * s, cy + 5.5 * s));

    if (muted) {
        const QColor redColor(220, 40, 40);
        painter->setPen(QPen(redColor, qMax(1.5, 1.8 * s), Qt::SolidLine, Qt::RoundCap));
        painter->drawLine(QPointF(cx - 4.5 * s, cy - 4.5 * s), QPointF(cx + 4.5 * s, cy + 4.5 * s));
    }

    painter->restore();
}

QIcon AudioIcon::speakerIcon(qreal volume, bool muted, int size, const QColor &color)
{
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    paintSpeaker(&p, QRect(0, 0, size, size), volume, muted, color);
    p.end();
    return QIcon(pixmap);
}

QIcon AudioIcon::microphoneIcon(bool muted, int size, const QColor &color)
{
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    paintMicrophone(&p, QRect(0, 0, size, size), muted, color);
    p.end();
    return QIcon(pixmap);
}

} // namespace bqs::shell
