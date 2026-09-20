#include "shell/deskbar/status/StatusNotifierWidget.hpp"

#include "shell/statusnotifier/StatusNotifierItemProxy.hpp"

#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

namespace bqs::shell {

StatusNotifierWidget::StatusNotifierWidget(StatusNotifierItemProxy *item, QWidget *parent)
    : QWidget(parent), m_item(item)
{
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setAccessibleName(item->title().isEmpty() ? item->id() : item->title());
    connect(item, &StatusNotifierItemProxy::changed, this, [this] {
        if (!m_item)
            return;
        setAccessibleName(m_item->title().isEmpty() ? m_item->id() : m_item->title());
        setAccessibleDescription(m_item->toolTipSubTitle());
        update();
    });
}

StatusNotifierItemProxy *StatusNotifierWidget::item() const
{
    return m_item;
}

QSize StatusNotifierWidget::sizeHint() const
{
    return QSize(20, 20);
}

void StatusNotifierWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    if (!m_item)
        return;

    const bool needsAttention = m_item->status() == QLatin1String("NeedsAttention");
    QIcon icon = needsAttention ? m_item->attentionIcon() : m_item->icon();
    if (icon.isNull())
        icon = m_item->icon();

    QPainter painter(this);
    if (needsAttention) {
        QColor emphasis = palette().color(QPalette::Highlight);
        emphasis.setAlpha(72);
        painter.fillRect(rect().adjusted(1, 1, -1, -1), emphasis);
    }
    const QRect target = rect().adjusted(2, 2, -2, -2);
    icon.paint(&painter, target, Qt::AlignCenter, QIcon::Normal);
    const QIcon overlay = m_item->overlayIcon();
    if (!overlay.isNull()) {
        const int size = qMax(8, target.width() / 2);
        overlay.paint(&painter, QRect(target.right() - size + 1, target.bottom() - size + 1, size, size));
    }
    if (hasFocus() || needsAttention) {
        painter.setPen(palette().color(needsAttention ? QPalette::Link : QPalette::Highlight));
        painter.drawRect(rect().adjusted(0, 0, -1, -1));
    }
}

void StatusNotifierWidget::mousePressEvent(QMouseEvent *event)
{
    m_pressedButton = event->button();
    event->accept();
}

void StatusNotifierWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (!m_item || event->button() != m_pressedButton || !rect().contains(event->position().toPoint())) {
        m_pressedButton = Qt::NoButton;
        return;
    }
    m_pressedButton = Qt::NoButton;
    const QPoint global = event->globalPosition().toPoint();
    if (event->button() == Qt::LeftButton) {
        if (m_item->itemIsMenu())
            emit menuRequested(m_item, global);
        else {
            emit activated(m_item);
            m_item->activate(global);
        }
    } else if (event->button() == Qt::MiddleButton) {
        m_item->secondaryActivate(global);
    } else if (event->button() == Qt::RightButton) {
        if (!m_item->menuPath().path().isEmpty())
            emit menuRequested(m_item, global);
        else
            m_item->contextMenu(global);
    }
}

void StatusNotifierWidget::wheelEvent(QWheelEvent *event)
{
    if (!m_item)
        return;
    const QPoint delta = event->angleDelta();
    if (qAbs(delta.x()) > qAbs(delta.y()))
        m_item->scroll(delta.x(), Qt::Horizontal);
    else
        m_item->scroll(delta.y(), Qt::Vertical);
    event->accept();
}

void StatusNotifierWidget::mouseMoveEvent(QMouseEvent *event)
{
    if (m_item && (!m_item->toolTipTitle().isEmpty() || !m_item->toolTipSubTitle().isEmpty()))
        emit toolTipRequested(m_item, event->globalPosition().toPoint());
}

void StatusNotifierWidget::leaveEvent(QEvent *event)
{
    Q_UNUSED(event);
    emit toolTipHidden();
}

} // namespace bqs::shell
