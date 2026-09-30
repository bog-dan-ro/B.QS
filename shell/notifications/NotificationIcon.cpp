#include "shell/notifications/NotificationIcon.hpp"
#include "decorations/BeLook.hpp"

#include <QPainter>
#include <QPainterPath>
#include <QtMath>

namespace bqs::notifications {

void NotificationIcon::paintBell(QPainter *painter, const QRect &rect, bool dnd,
                                qreal ringPhase, bool hasUnread, const QColor &color)
{
    if (!painter || rect.isEmpty())
        return;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);

    const qreal w = rect.width();
    const qreal h = rect.height();
    const qreal cx = rect.center().x() + 0.5;
    const qreal cy = rect.center().y() + 0.5;
    const qreal s = qMin(w, h) / 20.0;

    const bool isRinging = (ringPhase > 0.0 && ringPhase <= 1.0 && !dnd);
    const QColor baseColor = color.isValid() ? color : look::text();

    // 1. Draw radiating acoustic waves if ringing (drawn in background before rotation)
    if (isRinging) {
        const qreal damping = 1.0 - ringPhase;
        const int waveAlpha = qBound(50, static_cast<int>(255 * damping), 255);
        QColor waveColor(240, 160, 0, waveAlpha); // vibrant notification gold

        QPen wavePen(waveColor, qMax(1.2, 1.4 * s));
        wavePen.setCapStyle(Qt::RoundCap);
        painter->setPen(wavePen);
        painter->setBrush(Qt::NoBrush);

        // Acoustic arcs on left and right
        const qreal rInner = 8.5 * s;
        const qreal rOuter = 11.5 * s;

        // Left waves
        painter->drawArc(QRectF(cx - rInner, cy - rInner, 2 * rInner, 2 * rInner), 130 * 16, 100 * 16);
        painter->drawArc(QRectF(cx - rOuter, cy - rOuter, 2 * rOuter, 2 * rOuter), 140 * 16, 80 * 16);

        // Right waves
        painter->drawArc(QRectF(cx - rInner, cy - rInner, 2 * rInner, 2 * rInner), -50 * 16, 100 * 16);
        painter->drawArc(QRectF(cx - rOuter, cy - rOuter, 2 * rOuter, 2 * rOuter), -40 * 16, 80 * 16);
    }

    // 2. Bell rotation and color
    painter->save();
    const qreal pivotY = cy - 5.5 * s;

    QColor bellFill;
    QColor bellOutline;

    if (isRinging) {
        // Damped harmonic oscillation for 2-second ringing
        const qreal cycles = 5.0;
        const qreal damping = 1.0 - ringPhase;
        const qreal angle = 22.0 * qSin(ringPhase * 2.0 * M_PI * cycles) * damping;

        painter->translate(cx, pivotY);
        painter->rotate(angle);
        painter->translate(-cx, -pivotY);

        bellFill = QColor(255, 195, 0); // Vibrant BeOS gold/activeTab
        bellOutline = QColor(40, 30, 0);
    } else if (dnd) {
        bellFill = look::tint(baseColor, 0.6);
        bellOutline = baseColor;
    } else {
        bellFill = baseColor;
        bellOutline = baseColor;
    }

    // Top loop
    painter->setPen(QPen(bellOutline, qMax(1.0, 1.2 * s)));
    painter->setBrush(Qt::NoBrush);
    painter->drawEllipse(QRectF(cx - 1.5 * s, cy - 7.5 * s, 3.0 * s, 3.0 * s));

    // Clapper at bottom
    painter->setPen(Qt::NoPen);
    painter->setBrush(isRinging ? QColor(80, 50, 0) : bellFill);
    painter->drawEllipse(QRectF(cx - 1.6 * s, cy + 3.8 * s, 3.2 * s, 3.2 * s));

    // Bell body
    QPainterPath bellPath;
    bellPath.moveTo(cx - 2.0 * s, cy - 4.5 * s);
    bellPath.cubicTo(cx - 2.2 * s, cy - 2.0 * s, cx - 4.5 * s, cy + 1.2 * s, cx - 6.2 * s, cy + 3.2 * s);
    bellPath.lineTo(cx + 6.2 * s, cy + 3.2 * s);
    bellPath.cubicTo(cx + 4.5 * s, cy + 1.2 * s, cx + 2.2 * s, cy - 2.0 * s, cx + 2.0 * s, cy - 4.5 * s);
    bellPath.closeSubpath();

    painter->setPen(QPen(bellOutline, qMax(1.0, 1.0 * s)));
    painter->setBrush(bellFill);
    painter->drawPath(bellPath);

    // Rim bar
    QRectF rimRect(cx - 6.8 * s, cy + 2.8 * s, 13.6 * s, 1.8 * s);
    painter->drawRoundedRect(rimRect, 0.8 * s, 0.8 * s);

    painter->restore(); // undo rotation

    // 3. Do Not Disturb slash
    if (dnd) {
        const qreal slashOffset = 7.0 * s;
        // White backing outline for contrast
        QPen bgPen(look::panel(), qMax(2.5, 3.2 * s), Qt::SolidLine, Qt::RoundCap);
        painter->setPen(bgPen);
        painter->drawLine(QPointF(cx - slashOffset, cy - slashOffset),
                         QPointF(cx + slashOffset, cy + slashOffset));

        // Red slash
        QPen slashPen(QColor(215, 35, 35), qMax(1.6, 2.0 * s), Qt::SolidLine, Qt::RoundCap);
        painter->setPen(slashPen);
        painter->drawLine(QPointF(cx - slashOffset, cy - slashOffset),
                         QPointF(cx + slashOffset, cy + slashOffset));
    }

    // 4. Unread indicator dot
    if (hasUnread && !isRinging && !dnd) {
        const qreal badgeR = 2.4 * s;
        const QPointF badgeCenter(rect.right() - 2.5 * s, rect.top() + 3.0 * s);

        // White border
        painter->setPen(Qt::NoPen);
        painter->setBrush(look::panel());
        painter->drawEllipse(badgeCenter, badgeR + 0.8 * s, badgeR + 0.8 * s);

        // Blue/Orange dot
        painter->setBrush(QColor(25, 118, 210));
        painter->drawEllipse(badgeCenter, badgeR, badgeR);
    }

    painter->restore();
}

QPixmap NotificationIcon::bellPixmap(bool dnd, qreal ringPhase, bool hasUnread,
                                    int size, const QColor &color)
{
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    paintBell(&painter, QRect(0, 0, size, size), dnd, ringPhase, hasUnread, color);
    return pixmap;
}

QIcon NotificationIcon::bellIcon(bool dnd, bool ringing, bool hasUnread,
                                int size, const QColor &color)
{
    return QIcon(bellPixmap(dnd, ringing ? 0.3 : 0.0, hasUnread, size, color));
}

} // namespace bqs::notifications
