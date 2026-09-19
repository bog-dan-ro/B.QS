#include "shell/deskbar/RunningAppWidget.hpp"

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
    count = qMax(1, count);
    setGroupCount(count);
    setAccessibleDescription(tr("%n window(s)", nullptr, count));
}

} // namespace bqs::shell
