#include "platform/backend/NestedWindow.hpp"

#include "compositor/Compositor.hpp"

#include <QCursor>
#include <QEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>

namespace bqs {

NestedWindow::NestedWindow(Compositor *compositor)
    : QOpenGLWindow(QOpenGLWindow::NoPartialUpdate), m_compositor(compositor)
{
    Q_ASSERT(m_compositor);
    connect(m_compositor, &Compositor::renderRequested, this, &NestedWindow::requestUpdate);
}

bool NestedWindow::event(QEvent *event)
{
    if (event->type() == QEvent::Leave)
        m_compositor->clearPointerFocus();
    return QOpenGLWindow::event(event);
}

void NestedWindow::initializeGL()
{
    m_rendererReady = m_renderer.initialize();
    if (!m_rendererReady)
        qFatal("B.QS could not initialize its OpenGL 1.3 renderer");
    m_compositor->initialize();
}

void NestedWindow::paintGL()
{
    if (!m_rendererReady)
        return;

    m_compositor->render(&m_renderer, size(), devicePixelRatio());
}

void NestedWindow::mousePressEvent(QMouseEvent *event)
{
    const QPoint position = event->position().toPoint();
    m_compositor->handleMousePress(position, event->button());
    updateCursor(position);
}

void NestedWindow::mouseReleaseEvent(QMouseEvent *event)
{
    const QPoint position = event->position().toPoint();
    m_compositor->handleMouseRelease(position, event->button(), event->buttons());
    updateCursor(position);
}

void NestedWindow::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint position = event->position().toPoint();
    m_compositor->handleMouseMove(position);
    updateCursor(position);
}

void NestedWindow::wheelEvent(QWheelEvent *event)
{
    m_compositor->handleMouseWheel(event->angleDelta());
}

void NestedWindow::keyPressEvent(QKeyEvent *event)
{
    m_compositor->handleKeyPress(event->nativeScanCode());
}

void NestedWindow::keyReleaseEvent(QKeyEvent *event)
{
    m_compositor->handleKeyRelease(event->nativeScanCode());
}

/*!
 * The nested backend shows the resize cursors itself. On the DRM/KMS backend
 * this becomes a compositor-drawn cursor plane instead.
 */
void NestedWindow::updateCursor(const QPoint &position)
{
    const Qt::CursorShape shape = m_compositor->cursorShape(position);
    if (shape == m_cursorShape)
        return;

    m_cursorShape = shape;
    setCursor(QCursor(shape));
}

} // namespace bqs
