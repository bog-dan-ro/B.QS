#pragma once

#include "shell/statusnotifier/StatusNotifierItemProxy.hpp"

#include <QPointer>
#include <QWidget>

namespace bqs::shell {

class StatusNotifierWidget final : public QWidget
{
    Q_OBJECT

public:
    explicit StatusNotifierWidget(StatusNotifierItemProxy *item, QWidget *parent = nullptr);

    StatusNotifierItemProxy *item() const;
    QSize sizeHint() const override;

Q_SIGNALS:
    void activated(bqs::shell::StatusNotifierItemProxy *item);
    void menuRequested(bqs::shell::StatusNotifierItemProxy *item, const QPoint &globalPosition);
    void toolTipRequested(bqs::shell::StatusNotifierItemProxy *item, const QPoint &globalPosition);
    void toolTipHidden();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QPointer<StatusNotifierItemProxy> m_item;
    Qt::MouseButton m_pressedButton = Qt::NoButton;
};

} // namespace bqs::shell
