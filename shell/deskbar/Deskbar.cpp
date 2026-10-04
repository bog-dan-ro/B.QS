#include "shell/deskbar/Deskbar.hpp"

#include "decorations/BeLook.hpp"
#include "shell/MenuView.hpp"
#include "shell/deskbar/DeskbarButton.hpp"
#include "shell/deskbar/TrayWidget.hpp"
#include "shell/deskbar/applets/AudioApplet.hpp"
#include "shell/deskbar/applets/ClockApplet.hpp"
#include "shell/deskbar/applets/DesktopNotificationApplet.hpp"
#include "shell/deskbar/applets/SystemMonitorApplet.hpp"

#include <QBoxLayout>
#include <QIcon>
#include <QPainter>

namespace bqs::shell {
namespace {

constexpr int kDeskbarWidth = 136;

} // namespace

Deskbar::Deskbar(StatusNotifierManager *statusNotifierManager, QWidget *parent) : ShellWidget(parent)
{
    setMinimumWidth(kDeskbarMinWidth);
    setMaximumWidth(m_maxWidth);

    auto *layout = new QBoxLayout(QBoxLayout::TopToBottom, this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_startButton = new DeskbarButton(DeskbarButton::Role::Header, this);
    m_startButton->setObjectName(QStringLiteral("deskbarStartButton"));
    m_startButton->setCheckable(true);
    m_startButton->setIcon(QIcon(QStringLiteral(":/bqs/bqs-logo.png")));
    m_startButton->setIconSize(QSize(63, 22));
    m_startButton->setAccessibleName(tr("B.QS applications"));
    m_startButton->setFixedHeight(24);

    m_tray = new TrayWidget(statusNotifierManager, this);
    m_tray->setMinimumHeight(21);
    m_apps = new RunningAppsArea(this);

    layout->addWidget(m_startButton);
    layout->addWidget(m_tray);
    layout->addWidget(m_apps);
    layout->addStretch(1);

    connect(m_startButton, &QAbstractButton::clicked, this, &Deskbar::logoClicked);
    connect(m_apps, &RunningAppsArea::applicationActivated, this, &Deskbar::applicationActivated);
    connect(m_apps, &RunningAppsArea::applicationMenuRequested, this, &Deskbar::applicationMenuRequested);
    connect(m_tray, &TrayWidget::statusItemActivated, this, &Deskbar::statusItemActivated);
    connect(m_tray, &TrayWidget::statusMenuRequested, this, &Deskbar::statusMenuRequested);
    connect(m_tray, &TrayWidget::statusToolTipRequested, this, &Deskbar::statusToolTipRequested);
    connect(m_tray, &TrayWidget::statusToolTipHidden, this, &Deskbar::statusToolTipHidden);
    connect(m_tray, &TrayWidget::customMenuRequested, this, &Deskbar::customMenuRequested);
    connect(m_tray, &TrayWidget::toolTipRequested, this, &Deskbar::toolTipRequested);
    connect(m_tray, &TrayWidget::toolTipHidden, this, &Deskbar::toolTipHidden);
    connect(m_tray, &TrayWidget::audioManagerRequested, this, &Deskbar::audioManagerRequested);
    connect(m_tray, &TrayWidget::notificationManagerRequested, this, &Deskbar::notificationManagerRequested);
    connect(m_tray, &TrayWidget::widthChangeRequested, this, &Deskbar::setPreferredWidth);
    show();
}

void Deskbar::setApplications(const QList<RunningAppsArea::Application> &applications)
{
    m_apps->setApplications(applications);
    updateGeometry();
    invalidate();
}

void Deskbar::setMenuOpen(bool open)
{
    m_startButton->setChecked(open);
}

void Deskbar::setOrientation(Qt::Orientation orientation)
{
    if (m_orientation == orientation)
        return;
    m_orientation = orientation;
    auto *layout = qobject_cast<QBoxLayout *>(this->layout());
    layout->setDirection(orientation == Qt::Vertical ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    m_apps->setOrientation(orientation);
    m_tray->setOrientation(orientation == Qt::Vertical ? Qt::Horizontal : Qt::Vertical);
    updateGeometry();
    invalidate();
}

void Deskbar::setPreferredWidth(int width)
{
    const int clamped = std::clamp(width, kDeskbarMinWidth, m_maxWidth);
    if (m_preferredWidth == clamped)
        return;
    m_preferredWidth = clamped;
    resize(m_preferredWidth, height());
    updateGeometry();
    invalidate();
    emit widthChanged(m_preferredWidth);
}

void Deskbar::setMaxWidth(int maxWidth)
{
    m_maxWidth = (std::max)(kDeskbarMinWidth, maxWidth);
    setMaximumWidth(m_maxWidth);
    if (m_preferredWidth > m_maxWidth)
        setPreferredWidth(m_maxWidth);
}

int Deskbar::preferredWidth() const
{
    return m_orientation == Qt::Vertical ? m_preferredWidth : sizeHint().width();
}

QSize Deskbar::preferredSize() const
{
    QSize preferred = layout()->sizeHint();
    if (m_orientation == Qt::Vertical)
        preferred.setWidth(m_preferredWidth);
    return preferred;
}

QPoint Deskbar::menuAnchor() const
{
    return QPoint(width(), m_startButton->geometry().bottom() + 1);
}

bool Deskbar::isPaused() const
{
    return m_tray ? m_tray->isPaused() : false;
}

void Deskbar::setPaused(bool paused)
{
    if (m_tray)
        m_tray->setPaused(paused);
}

SystemMonitorApplet *Deskbar::systemMonitor() const
{
    return m_tray ? m_tray->systemMonitor() : nullptr;
}

AudioApplet *Deskbar::audioApplet() const
{
    return m_tray ? m_tray->audioApplet() : nullptr;
}

DesktopNotificationApplet *Deskbar::notificationApplet() const
{
    return m_tray ? m_tray->notificationApplet() : nullptr;
}

ClockApplet *Deskbar::clock() const
{
    return m_tray ? m_tray->clock() : nullptr;
}

void Deskbar::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
}

} // namespace bqs::shell
