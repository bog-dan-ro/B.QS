#pragma once

#include <QImage>
#include <QProcessEnvironment>
#include <QRegion>
#include <QWidget>

namespace bqs::shell {

class PaintWatcher;

/*!
 * A shell layer: a Qt Widgets tree that B.QS composites itself.
 *
 * The shell is part of the compositor process, so its widgets must never become
 * windows of the host session. A ShellWidget is therefore marked
 * \c WA_DontShowOnScreen - Qt then runs layouts, hover and paint logic as usual
 * but never creates or shows a platform window - and B.QS pulls the pixels out
 * with QWidget::render() into a compositor-owned QImage.
 *
 * Repaints are detected generically. Any child calling update() dirties Qt's own
 * backing store and posts a QEvent::UpdateRequest to the top-level widget. While
 * Qt handles that request it repaints every dirty widget, and each of them receives
 * a QPaintEvent carrying the region it repaints. This class collects those regions.
 * They are the layer's damage: only they are re-rendered into the image, handed to
 * the renderer to upload, and reported to the compositor as damage.
 *
 * The paint events are watched by an application event filter, because those run
 * before any widget's own filters. A per-widget filter misses a scroll area's
 * viewport: QAbstractScrollArea installs its own filter there after parenting it,
 * and that filter consumes the viewport's paint events.
 *
 * Qt changes its backing store without a paint event in exactly two places. They
 * are the blits that move pixels for a moved or scrolled opaque widget
 * (QWidgetPrivate::moveRect() and scrollRect() in qwidgetrepaintmanager.cpp).
 * disableBackingStoreBlits() turns both off, so those widgets are repainted too.
 */
class ShellWidget : public QWidget
{
    Q_OBJECT

public:
    explicit ShellWidget(QWidget *parent = nullptr);

    /*!
     * Make Qt repaint moved and scrolled widgets instead of blitting their old
     * pixels. Qt reads the switches once, on the first move or scroll in the
     * process, so this must run before any widget exists.
     */
    static void disableBackingStoreBlits();
    //! Undo disableBackingStoreBlits() in \a environment, for a launched client.
    static void restoreClientEnvironment(QProcessEnvironment &environment);

    //! The layer's pixels, re-rendered only where something changed.
    const QImage &backingImage(qreal devicePixelRatio);
    quint64 revision() const;
    /*!
     * The pixels of backingImage() that changed from the previous revision, in
     * image pixels: all of them after a resize, a new device pixel ratio or
     * invalidate().
     */
    QRegion revisionDamage() const;

public Q_SLOTS:
    //! Re-render the whole layer.
    void invalidate();

Q_SIGNALS:
    //! \a region, in widget coordinates, changed.
    void damaged(const QRegion &region);

protected:
    bool event(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    friend class PaintWatcher;

    //! Qt painted \a region of \a widget, a widget of this layer, in widget coordinates.
    void notePaint(QWidget *widget, const QRegion &region);
    void addDamage(const QRegion &region);
    void renderRegion(QImage &image, const QRegion &region);
    void verifyDamage(const QRegion &region);

    QImage m_image;
    //! Changed since the image was last rendered, in widget coordinates.
    QRegion m_damage;
    //! Painted by Qt during the update request being handled.
    QRegion m_syncDamage;
    QRegion m_revisionDamage;
    quint64 m_revision = 0;
    qreal m_devicePixelRatio = 0.0;
    bool m_dirty = true;
    bool m_fullRepaint = true;
    bool m_rendering = false;
    bool m_syncing = false;
};

} // namespace bqs::shell
