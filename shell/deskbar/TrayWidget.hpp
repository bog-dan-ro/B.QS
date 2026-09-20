#pragma once

#include "shell/statusnotifier/StatusNotifierItemProxy.hpp"

#include <QWidget>

class QLabel;
class QTimer;

namespace bqs::shell {

class StatusAreaWidget;
class StatusNotifierManager;

class TrayWidget final : public QWidget
{
    Q_OBJECT

public:
    explicit TrayWidget(StatusNotifierManager *manager, QWidget *parent = nullptr);

    void setOrientation(Qt::Orientation orientation);

Q_SIGNALS:
    void statusItemActivated(bqs::shell::StatusNotifierItemProxy *item);
    void statusMenuRequested(bqs::shell::StatusNotifierItemProxy *item, const QPoint &globalPosition);
    void statusToolTipRequested(bqs::shell::StatusNotifierItemProxy *item, const QPoint &globalPosition);
    void statusToolTipHidden();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void updateClock();

    StatusAreaWidget *m_statusArea = nullptr;
    QLabel *m_clock = nullptr;
    QTimer *m_clockTimer = nullptr;
    Qt::Orientation m_orientation = Qt::Horizontal;
};

} // namespace bqs::shell
