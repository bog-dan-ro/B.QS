#include "shell/ShellWidget.hpp"

#include <QEvent>
#include <QResizeEvent>

namespace bqs::shell {

ShellWidget::ShellWidget(QWidget *parent) : QWidget(parent)
{
    if (!parent) {
        setAttribute(Qt::WA_DontShowOnScreen);
        setAttribute(Qt::WA_OpaquePaintEvent);
    }
    setAutoFillBackground(false);
    setFocusPolicy(Qt::NoFocus);
}

const QImage &ShellWidget::backingImage(qreal devicePixelRatio)
{
    if (!m_dirty && qFuzzyCompare(m_devicePixelRatio, devicePixelRatio) && !m_image.isNull())
        return m_image;

    m_devicePixelRatio = devicePixelRatio;
    m_dirty = false;

    if (size().isEmpty()) {
        m_image = QImage();
        ++m_revision;
        return m_image;
    }

    const QSize pixelSize = (QSizeF(size()) * devicePixelRatio).toSize();
    if (m_image.size() != pixelSize) {
        // RGBA8888 is byte-ordered, so it needs no conversion before
        // glTexImage2D() and behaves the same way on the big-endian target.
        m_image = QImage(pixelSize, QImage::Format_RGBA8888_Premultiplied);
        m_image.setDevicePixelRatio(devicePixelRatio);
    }
    m_image.fill(Qt::transparent);
    render(&m_image, QPoint(), QRegion(), QWidget::DrawChildren);
    ++m_revision;
    return m_image;
}

quint64 ShellWidget::revision() const
{
    return m_revision;
}

void ShellWidget::invalidate()
{
    m_dirty = true;
    emit damaged();
}

bool ShellWidget::event(QEvent *event)
{
    // Qt asking for a repaint is our damage signal; the pixels are produced by
    // render() instead of by syncing a backing store that is never flushed.
    if (event->type() == QEvent::UpdateRequest) {
        invalidate();
        return true;
    }
    return QWidget::event(event);
}

void ShellWidget::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    invalidate();
}

} // namespace bqs::shell
