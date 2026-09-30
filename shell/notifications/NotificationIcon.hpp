#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QRect>

class QPainter;

namespace bqs::notifications {

class NotificationIcon
{
public:
    static void paintBell(QPainter *painter, const QRect &rect, bool dnd,
                          qreal ringPhase = 0.0, bool hasUnread = false,
                          const QColor &color = QColor());

    static QPixmap bellPixmap(bool dnd, qreal ringPhase = 0.0, bool hasUnread = false,
                             int size = 20, const QColor &color = QColor());

    static QIcon bellIcon(bool dnd, bool ringing = false, bool hasUnread = false,
                          int size = 20, const QColor &color = QColor());
};

} // namespace bqs::notifications
