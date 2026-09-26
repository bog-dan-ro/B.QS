#include "platform/backend/NestedWindow.hpp"

#include "compositor/Compositor.hpp"
#include "platform/CursorTheme.hpp"

#include <QCursor>
#include <QPixmap>
#include <QEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>

namespace bqs {

NestedWindow::NestedWindow(Compositor *compositor)
    : QOpenGLWindow(QOpenGLWindow::NoPartialUpdate), m_compositor(compositor)
{
    Q_ASSERT(m_compositor);
    /*
     * NoPartialUpdate draws directly into a native back buffer whose previous
     * contents Qt does not preserve. Repaint every requested frame completely
     * so double and triple-buffer rotation cannot expose stale shell pixels.
     * An idle compositor still requests no frames at all.
     */
    m_compositor->setFullRepaint(true);
    connect(m_compositor, &Compositor::renderRequested, this, &NestedWindow::requestUpdate);
    connect(m_compositor, &Compositor::cursorShapeChanged, this, [this] {
        updateCursor(mapToOutput(mapFromGlobal(QCursor::pos())));
    });
}

bool NestedWindow::event(QEvent *event)
{
    switch (event->type()) {
    case QEvent::Leave:
        m_compositor->clearPointerFocus();
        break;
    case QEvent::Resize:
    case QEvent::Expose:
        // The contents of a resized or newly exposed buffer are undefined, so
        // the next frame cannot rely on the damage history.
        m_compositor->requestFullRepaint();
        break;
    default:
        break;
    }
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

    /*
     * The compositor works in output pixels, not in the host desktop's logical
     * units. One B.QS pixel is one pixel of the window B.QS is nested in, so the
     * shell and the frames look the same here as they will on the real output,
     * and a host running at a fractional scale factor changes nothing.
     */
    m_compositor->render(&m_renderer, outputSize(), 1.0);
}

QSize NestedWindow::outputSize() const
{
    return size() * devicePixelRatio();
}

QPoint NestedWindow::mapToOutput(const QPointF &position) const
{
    return (position * devicePixelRatio()).toPoint();
}

void NestedWindow::mousePressEvent(QMouseEvent *event)
{
    const QPoint position = mapToOutput(event->position());
    m_compositor->handleMousePress(position, event->button());
    updateCursor(position);
}

void NestedWindow::mouseReleaseEvent(QMouseEvent *event)
{
    const QPoint position = mapToOutput(event->position());
    m_compositor->handleMouseRelease(position, event->button(), event->buttons());
    updateCursor(position);
}

void NestedWindow::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint position = mapToOutput(event->position());
    m_compositor->handleMouseMove(position);
    updateCursor(position);
}

void NestedWindow::wheelEvent(QWheelEvent *event)
{
    m_compositor->handleMouseWheel(event->angleDelta());
}

void NestedWindow::keyPressEvent(QKeyEvent *event)
{
    m_compositor->handleKeyPress(event);
}

void NestedWindow::keyReleaseEvent(QKeyEvent *event)
{
    m_compositor->handleKeyRelease(event);
}

/*!
 * The nested backend has the host draw the pointer, from B.QS's own theme so
 * that it looks the same here as it does on the hardware cursor plane the
 * DRM/KMS backend drives.
 */
void NestedWindow::updateCursor(const QPoint &position)
{
    const Qt::CursorShape shape = m_compositor->cursorShape(position);
    if (shape == m_cursorShape)
        return;

    m_cursorShape = shape;
    const platform::CursorSprite &sprite = platform::cursorSprite(shape);
    if (sprite.image.isNull())
        setCursor(QCursor(shape));
    else
        setCursor(QCursor(QPixmap::fromImage(sprite.image), sprite.hotspot.x(), sprite.hotspot.y()));
}

} // namespace bqs
