#include "shell/deskbar/RunningAppWidget.hpp"

#include <QContextMenuEvent>
#include <QMouseEvent>

namespace bqs::shell {

RunningAppWidget::RunningAppWidget(const QString &applicationId, QWidget *parent)
    : DeskbarButton(Role::Application, parent), m_applicationId(applicationId)
{
    setCheckable(true);
    setDisclosureVisible(true);
    setAccessibleName(applicationId);
    connect(this, &QAbstractButton::clicked, this, [this] { emit applicationActivated(m_applicationId); });
}

QString RunningAppWidget::applicationId() const
{
    return m_applicationId;
}

void RunningAppWidget::setApplicationName(const QString &name)
{
    if (text() == name)
        return;
    setText(name);
    setAccessibleName(name);
}

void RunningAppWidget::setApplicationIcon(const QIcon &icon)
{
    setIcon(icon);
}

void RunningAppWidget::setActive(bool active)
{
    setChecked(active);
}

void RunningAppWidget::setWindowCount(int count)
{
    // The disclosure arrow promises a list of windows; a pin without any has none.
    setDisclosureVisible(count > 0);
    setGroupCount(qMax(1, count));
    setAccessibleDescription(count > 0 ? tr("%n window(s)", nullptr, count) : tr("Not running"));
}

bool RunningAppWidget::isRunning() const
{
    return isDisclosureVisible();
}

void RunningAppWidget::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::RightButton) {
        event->accept();
        return;
    }
    DeskbarButton::mousePressEvent(event);
}

void RunningAppWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::RightButton) {
        // Open on release so the opening click cannot select a menu item.
        if (rect().contains(event->position().toPoint()))
            emit applicationMenuRequested(m_applicationId, event->globalPosition().toPoint());
        event->accept();
        return;
    }
    DeskbarButton::mouseReleaseEvent(event);
}

void RunningAppWidget::contextMenuEvent(QContextMenuEvent *event)
{
    // Mouse context menus are handled on release, including shell-routed input.
    if (event->reason() == QContextMenuEvent::Keyboard)
        emit applicationMenuRequested(m_applicationId, event->globalPos());
    event->accept();
}

} // namespace bqs::shell
