#pragma once

#include <QImage>
#include <QWidget>

namespace bqs::shell {

/*!
 * A shell layer: a Qt Widgets tree that B.QS composites itself.
 *
 * The shell is part of the compositor process, so its widgets must never become
 * windows of the host session. A ShellWidget is therefore marked
 * \c WA_DontShowOnScreen - Qt then runs layouts, hover and paint logic as usual
 * but never creates or shows a platform window - and B.QS pulls the pixels out
 * with QWidget::render() into a compositor-owned QImage.
 *
 * Repaints are detected generically: any child calling update() posts a
 * QEvent::UpdateRequest to the top-level widget, which this class swallows and
 * turns into damage. Qt's own backing store is never synced, so a widget tree is
 * painted exactly once per composited frame that needs it.
 */
class ShellWidget : public QWidget
{
    Q_OBJECT

public:
    explicit ShellWidget(QWidget *parent = nullptr);

    //! The layer's pixels, re-rendered only when something changed.
    const QImage &backingImage(qreal devicePixelRatio);
    quint64 revision() const;

public Q_SLOTS:
    void invalidate();

Q_SIGNALS:
    void damaged();

protected:
    bool event(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QImage m_image;
    quint64 m_revision = 0;
    qreal m_devicePixelRatio = 0.0;
    bool m_dirty = true;
};

} // namespace bqs::shell
