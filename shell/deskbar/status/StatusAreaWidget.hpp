#pragma once

#include "shell/statusnotifier/StatusNotifierItemProxy.hpp"

#include <QHash>
#include <QWidget>

class QBoxLayout;

namespace bqs::shell {

class StatusNotifierManager;
class StatusNotifierWidget;

class StatusAreaWidget final : public QWidget
{
    Q_OBJECT

public:
    explicit StatusAreaWidget(StatusNotifierManager *manager, QWidget *parent = nullptr);

    void setOrientation(Qt::Orientation orientation);

Q_SIGNALS:
    void itemActivated(bqs::shell::StatusNotifierItemProxy *item);
    void menuRequested(bqs::shell::StatusNotifierItemProxy *item, const QPoint &globalPosition);
    void toolTipRequested(bqs::shell::StatusNotifierItemProxy *item, const QPoint &globalPosition);
    void toolTipHidden();

private Q_SLOTS:
    void addItem(bqs::shell::StatusNotifierItemProxy *item);
    void removeItem(bqs::shell::StatusNotifierItemProxy *item);

private:
    QBoxLayout *m_layout = nullptr;
    QHash<StatusNotifierItemProxy *, StatusNotifierWidget *> m_widgets;
};

} // namespace bqs::shell
