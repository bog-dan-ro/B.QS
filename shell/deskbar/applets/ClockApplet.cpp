#include "shell/deskbar/applets/ClockApplet.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QTime>
#include <QTimer>

namespace bqs::shell {

ClockApplet::ClockApplet(QWidget *parent) : DeskbarApplet(parent)
{
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_label = new QLabel(this);
    m_label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_label->setForegroundRole(QPalette::WindowText);
    layout->addWidget(m_label);

    setFixedHeight(20);

    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    m_timer->setTimerType(Qt::TimerType::CoarseTimer);
    connect(m_timer, &QTimer::timeout, this, &ClockApplet::updateClock);

    updateClock();
    m_timer->start();
}

QSize ClockApplet::sizeHint() const
{
    return m_label->sizeHint();
}

QString ClockApplet::timeText() const
{
    return m_label->text();
}

void ClockApplet::updateClock()
{
    const QString text = QTime::currentTime().toString(QStringLiteral("HH:mm"));
    if (m_label->text() != text) {
        m_label->setText(text);
        updateGeometry();
    }
}

void ClockApplet::onPause()
{
    m_timer->stop();
}

void ClockApplet::onResume()
{
    updateClock();
    m_timer->start();
}

} // namespace bqs::shell
