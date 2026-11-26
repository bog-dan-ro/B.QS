#pragma once

#include "renderer/Gl13Renderer.hpp"
#include "platform/DisplayManager.hpp"

#include <QOpenGLWindow>

namespace bqs {

class Compositor;

class NestedWindow final : public QOpenGLWindow
{
    Q_OBJECT

public:
    explicit NestedWindow(Compositor *compositor, const QString &outputId = {});
    ~NestedWindow() override;
    bool applyConfiguration(const platform::DisplayConfiguration &configuration);
    const QString &outputId() const { return m_outputId; }

Q_SIGNALS:
    //! The current back buffer is complete, before the host swaps it.
    void frameRendered();

protected:
    bool event(QEvent *event) override;
    void initializeGL() override;
    void paintGL() override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;

private:
    //! The output size in pixels, which is what the compositor works in.
    QSize outputSize() const;
    QPoint mapToOutput(const QPointF &position) const;
    void updateCursor(const QPoint &position);

    Compositor *m_compositor = nullptr;
    QString m_outputId;
    Gl13Renderer m_renderer;
    bool m_rendererReady = false;
    Qt::CursorShape m_cursorShape = Qt::CustomCursor;
};

} // namespace bqs
