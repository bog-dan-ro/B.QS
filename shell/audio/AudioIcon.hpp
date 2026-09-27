#pragma once

#include <QColor>
#include <QIcon>
#include <QPainter>
#include <QRect>

namespace bqs::shell {

class AudioIcon
{
public:
    static void paintSpeaker(QPainter *painter, const QRect &rect, qreal volume, bool muted, const QColor &color = QColor());
    static void paintMicrophone(QPainter *painter, const QRect &rect, bool muted, const QColor &color = QColor());

    static QIcon speakerIcon(qreal volume, bool muted, int size = 16, const QColor &color = QColor());
    static QIcon microphoneIcon(bool muted, int size = 16, const QColor &color = QColor());
};

} // namespace bqs::shell
