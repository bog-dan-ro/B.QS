#include "shell/deskbar/RunningAppsArea.hpp"

#include "shell/deskbar/RunningAppWidget.hpp"

#include <QBoxLayout>
#include <QSet>

namespace bqs::shell {

RunningAppsArea::RunningAppsArea(QWidget *parent) : QWidget(parent)
{
    m_layout = new QBoxLayout(QBoxLayout::TopToBottom, this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(0);
    m_layout->setAlignment(Qt::AlignTop);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void RunningAppsArea::setApplications(const QList<Application> &applications)
{
    QSet<QString> wanted;
    for (const Application &application : applications)
        wanted.insert(application.id);

    for (auto it = m_apps.begin(); it != m_apps.end();) {
        if (wanted.contains(it.key())) {
            ++it;
            continue;
        }
        delete it.value();
        it = m_apps.erase(it);
    }

    for (const Application &application : applications) {
        RunningAppWidget *widget = m_apps.value(application.id);
        if (!widget) {
            widget = new RunningAppWidget(application.id, this);
            connect(widget, &RunningAppWidget::applicationActivated, this, &RunningAppsArea::applicationActivated);
            connect(widget, &RunningAppWidget::applicationMenuRequested, this, &RunningAppsArea::applicationMenuRequested);
            m_apps.insert(application.id, widget);
        }
        widget->setApplicationName(application.name);
        widget->setApplicationIcon(application.icon);
        widget->setWindowCount(application.windowCount);
        widget->setActive(application.active);
        m_layout->addWidget(widget);
    }
    updateGeometry();
}

void RunningAppsArea::setOrientation(Qt::Orientation orientation)
{
    if (m_orientation == orientation)
        return;
    m_orientation = orientation;
    m_layout->setDirection(orientation == Qt::Vertical ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    updateGeometry();
}

Qt::Orientation RunningAppsArea::orientation() const
{
    return m_orientation;
}

} // namespace bqs::shell
