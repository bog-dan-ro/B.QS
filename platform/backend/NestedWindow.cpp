#include "platform/backend/NestedWindow.hpp"

#include "compositor/Compositor.hpp"
#include "platform/CursorTheme.hpp"

#include <QCursor>
#include <algorithm>
#include <QPixmap>
#include <QEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>

namespace bqs {

NestedWindow::NestedWindow(Compositor *compositor, const QString &outputId)
    : QOpenGLWindow(QOpenGLWindow::NoPartialUpdate), m_compositor(compositor), m_outputId(outputId)
{
    Q_ASSERT(m_compositor);
    /*
     * NoPartialUpdate draws directly into a native back buffer whose previous
     * contents Qt does not preserve. Repaint every requested frame completely
     * so double and triple-buffer rotation cannot expose stale shell pixels.
     * An idle compositor still requests no frames at all.
     */
    m_compositor->setFullRepaint(true);
    setMinimumSize({320, 240});
    connect(m_compositor, &Compositor::renderRequested, this, &NestedWindow::requestUpdate);
    connect(this, &QOpenGLWindow::frameSwapped, this, [this] {
        m_compositor->finishSubsurfaceFrame(m_outputId);
    });
    connect(m_compositor, &Compositor::cursorShapeChanged, this, [this] {
        updateCursor(mapToOutput(mapFromGlobal(QCursor::pos())));
    });
}

NestedWindow::~NestedWindow()
{
    // The renderer owns GL resources and must die while its context is current.
    if (m_rendererReady)
        makeCurrent();
}

bool NestedWindow::applyConfiguration(const platform::DisplayConfiguration &configuration)
{
    if (configuration.id != m_outputId)
        return false;
    if (configuration.enabled) {
        resize((QSizeF(configuration.mode.size()) / devicePixelRatio()).toSize());
        show();
        requestUpdate();
    } else {
        hide();
    }
    return true;
}

bool NestedWindow::event(QEvent *event)
{
    switch (event->type()) {
    case QEvent::Close:
        if (std::count_if(m_compositor->displayManager()->displays().cbegin(),
                          m_compositor->displayManager()->displays().cend(),
                          [](const auto &d) { return d.configuration.enabled; }) > 1) {
            m_compositor->removeOutput(m_outputId);
        } else {
            emit m_compositor->quitRequested();
        }
        break;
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
    if (m_outputId.isEmpty()) {
        m_compositor->render(&m_renderer, outputSize(), 1.0);
    } else {
        auto *manager = m_compositor->displayManager();
        for (const auto &c : manager->configurations()) {
            if (c.id == m_outputId) {
                manager->updateMode(m_outputId, QWaylandOutputMode(outputSize(), c.mode.refreshRate()));
                break;
            }
        }
        m_compositor->renderOutput(&m_renderer, m_outputId);
    }
    emit frameRendered();
}

QSize NestedWindow::outputSize() const
{
    return size() * devicePixelRatio();
}

QPoint NestedWindow::mapToOutput(const QPointF &position) const
{
    for (const auto &c : m_compositor->displayManager()->configurations()) {
        if (c.id == m_outputId)
            return c.position + (position * devicePixelRatio() / c.scale()).toPoint();
    }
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
