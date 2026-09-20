#include "shell/deskbar/TrayWidget.hpp"

#include "decorations/BeLook.hpp"
#include "shell/deskbar/status/StatusAreaWidget.hpp"

#include <QBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QTimer>
#include <QTime>

namespace bqs::shell {
namespace {

constexpr int kGripExtent = 9;

void paintKnobble(QPainter *painter, const QPoint &position)
{
    painter->fillRect(QRect(position, QSize(2, 2)), look::shadow(look::deskbarTray()));
    painter->fillRect(QRect(position, QSize(1, 1)), look::light(look::deskbarTray()));
}

} // namespace

TrayWidget::TrayWidget(StatusNotifierManager *manager, QWidget *parent) : QWidget(parent)
{
    auto *layout = new QBoxLayout(QBoxLayout::LeftToRight, this);
    layout->setContentsMargins(4 + kGripExtent, 0, 7, 1);
    layout->setSpacing(3);

    m_statusArea = new StatusAreaWidget(manager, this);
    m_clock = new QLabel(this);
    m_clock->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_clock->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    layout->addWidget(m_statusArea);
    layout->addWidget(m_clock, 1);

    connect(m_statusArea, &StatusAreaWidget::itemActivated, this, &TrayWidget::statusItemActivated);
    connect(m_statusArea, &StatusAreaWidget::menuRequested, this, &TrayWidget::statusMenuRequested);
    connect(m_statusArea, &StatusAreaWidget::toolTipRequested, this, &TrayWidget::statusToolTipRequested);
    connect(m_statusArea, &StatusAreaWidget::toolTipHidden, this, &TrayWidget::statusToolTipHidden);
    m_clockTimer = new QTimer(this);
    m_clockTimer->setInterval(1000);
    m_clockTimer->setTimerType(Qt::TimerType::CoarseTimer);
    connect(m_clockTimer, &QTimer::timeout, this, &TrayWidget::updateClock);
    updateClock();
    m_clockTimer->start();
}

void TrayWidget::setOrientation(Qt::Orientation orientation)
{
    m_orientation = orientation;
    auto *layout = qobject_cast<QBoxLayout *>(this->layout());
    layout->setDirection(orientation == Qt::Horizontal ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    if (orientation == Qt::Horizontal)
        layout->setContentsMargins(4 + kGripExtent, 0, 7, 1);
    else
        layout->setContentsMargins(4, 1 + kGripExtent, 7, 1);
    m_statusArea->setOrientation(orientation);
}

void TrayWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.fillRect(rect(), look::deskbarTray());
    painter.fillRect(QRect(rect().left(), rect().bottom(), rect().width(), 1), look::deskbarTraySeparator());
    painter.fillRect(QRect(rect().right(), rect().top(), 1, rect().height()), look::frameEdge());

    if (m_orientation == Qt::Horizontal) {
        for (int y = 4; y + 1 < height() - 3; y += 4) {
            paintKnobble(&painter, QPoint(3, y));
            paintKnobble(&painter, QPoint(7, y));
        }
    } else {
        for (int x = 4; x + 1 < width() - 3; x += 4) {
            paintKnobble(&painter, QPoint(x, 3));
            paintKnobble(&painter, QPoint(x, 7));
        }
    }
}

void TrayWidget::updateClock()
{
    const QString text = QTime::currentTime().toString(QStringLiteral("HH:mm"));
    if (m_clock->text() != text)
        m_clock->setText(text);
}

} // namespace bqs::shell
