#include "shell/ShellWidget.hpp"

#include <QApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QResizeEvent>

#include <cmath>
#include <optional>
#include <utility>

namespace bqs::shell {

namespace {

//! A variable disableBackingStoreBlits() sets, with the value the process had before.
struct BlitSwitch
{
    const char *name;
    std::optional<QByteArray> inherited;
};

BlitSwitch blitSwitches[] = { { "QT_NO_FAST_MOVE", std::nullopt }, { "QT_NO_FAST_SCROLL", std::nullopt } };
bool blitsDisabled = false;

bool verifyEnabled()
{
    static const bool enabled = qEnvironmentVariableIntValue("BQS_VERIFY_SHELL_DAMAGE") != 0;
    return enabled;
}

int traceShellMs()
{
    static const int threshold = qEnvironmentVariableIntValue("BQS_TRACE_SHELL_MS");
    return threshold;
}

} // namespace

//! Hands every paint event of a shell layer's widgets to that layer.
class PaintWatcher final : public QObject
{
public:
    using QObject::QObject;

    static void ensureInstalled()
    {
        static PaintWatcher *watcher = nullptr;
        if (watcher)
            return;
        watcher = new PaintWatcher(qApp);
        qApp->installEventFilter(watcher);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::Paint && watched->isWidgetType()) {
            auto *widget = static_cast<QWidget *>(watched);
            if (auto *layer = qobject_cast<ShellWidget *>(widget->window()))
                layer->notePaint(widget, static_cast<QPaintEvent *>(event)->region());
        }
        return false;
    }
};

ShellWidget::ShellWidget(QWidget *parent) : QWidget(parent)
{
    if (!parent) {
        setAttribute(Qt::WA_DontShowOnScreen);
        setAttribute(Qt::WA_OpaquePaintEvent);
        if (!blitsDisabled)
            qWarning("ShellWidget: disableBackingStoreBlits() was not called; moved and scrolled "
                     "widgets can leave stale pixels");
        PaintWatcher::ensureInstalled();
    }
    setAutoFillBackground(false);
    setFocusPolicy(Qt::NoFocus);
}

void ShellWidget::disableBackingStoreBlits()
{
    if (blitsDisabled)
        return;
    blitsDisabled = true;
    for (BlitSwitch &blitSwitch : blitSwitches) {
        if (qEnvironmentVariableIsSet(blitSwitch.name))
            blitSwitch.inherited = qgetenv(blitSwitch.name);
        qputenv(blitSwitch.name, "1");
    }
}

void ShellWidget::restoreClientEnvironment(QProcessEnvironment &environment)
{
    if (!blitsDisabled)
        return;
    for (const BlitSwitch &blitSwitch : blitSwitches) {
        const QString name = QString::fromLatin1(blitSwitch.name);
        if (blitSwitch.inherited)
            environment.insert(name, QString::fromLocal8Bit(*blitSwitch.inherited));
        else
            environment.remove(name);
    }
}

const QImage &ShellWidget::backingImage(qreal devicePixelRatio)
{
    if (!m_dirty && qFuzzyCompare(m_devicePixelRatio, devicePixelRatio) && !m_image.isNull())
        return m_image;

    if (!qFuzzyCompare(m_devicePixelRatio, devicePixelRatio))
        m_fullRepaint = true;
    m_devicePixelRatio = devicePixelRatio;
    m_dirty = false;

    if (size().isEmpty()) {
        m_image = QImage();
        m_damage = QRegion();
        m_revisionDamage = QRegion();
        m_fullRepaint = true;
        ++m_revision;
        return m_image;
    }

    const QSize pixelSize = (QSizeF(size()) * devicePixelRatio).toSize();
    if (m_image.size() != pixelSize) {
        // RGBA8888 is byte-ordered, so it needs no conversion before
        // glTexImage2D() and behaves the same way on the big-endian target.
        m_image = QImage(pixelSize, QImage::Format_RGBA8888_Premultiplied);
        m_image.setDevicePixelRatio(devicePixelRatio);
        m_fullRepaint = true;
    }

    // A fractional ratio puts damage edges between image pixels, where a
    // clipped repaint and a whole one antialias differently.
    const qreal wholeRatio = std::round(devicePixelRatio);
    if (wholeRatio < 1.0 || !qFuzzyCompare(devicePixelRatio, wholeRatio))
        m_fullRepaint = true;

    const QRegion region = m_fullRepaint ? QRegion(rect()) : m_damage & rect();
    m_damage = QRegion();
    if (region.isEmpty())
        return m_image;

    QElapsedTimer paintTimer;
    if (traceShellMs() > 0)
        paintTimer.start();
    const bool fullRepaint = m_fullRepaint;

    if (m_fullRepaint) {
        m_image.fill(Qt::transparent);
        renderRegion(m_image, QRegion());
        m_revisionDamage = QRegion(m_image.rect());
    } else {
        renderRegion(m_image, region);
        const int ratio = int(wholeRatio);
        m_revisionDamage = QRegion();
        for (const QRect &r : region)
            m_revisionDamage |= QRect(r.topLeft() * ratio, r.size() * ratio);
        if (verifyEnabled())
            verifyDamage(region);
    }
    m_fullRepaint = false;
    ++m_revision;
    if (paintTimer.isValid() && paintTimer.elapsed() >= traceShellMs())
        qInfo() << "B.QS shell render ms" << objectName() << paintTimer.elapsed()
                << "full" << fullRepaint << "region" << region.boundingRect();
    return m_image;
}

quint64 ShellWidget::revision() const
{
    return m_revision;
}

QRegion ShellWidget::revisionDamage() const
{
    return m_revisionDamage;
}

void ShellWidget::invalidate()
{
    m_fullRepaint = true;
    addDamage(QRegion(rect()));
}

bool ShellWidget::event(QEvent *event)
{
    if (event->type() != QEvent::UpdateRequest)
        return QWidget::event(event);

    // Qt repaints its own backing store inside this call; eventFilter()
    // collects what it paints.
    QElapsedTimer updateTimer;
    if (traceShellMs() > 0)
        updateTimer.start();
    m_syncing = true;
    const bool handled = QWidget::event(event);
    m_syncing = false;
    if (!m_syncDamage.isEmpty())
        addDamage(std::exchange(m_syncDamage, QRegion()));
    if (updateTimer.isValid() && updateTimer.elapsed() >= traceShellMs())
        qInfo() << "B.QS shell update ms" << objectName() << updateTimer.elapsed()
                << "damage" << m_damage.boundingRect();
    return handled;
}

void ShellWidget::notePaint(QWidget *widget, const QRegion &region)
{
    // The paints of our own render() are not news.
    if (m_rendering)
        return;
    const QRegion painted = widget == this ? region : region.translated(widget->mapTo(this, QPoint()));
    if (m_syncing)
        m_syncDamage |= painted;
    else
        addDamage(painted);
}

void ShellWidget::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    invalidate();
}

void ShellWidget::addDamage(const QRegion &region)
{
    m_damage |= region;
    m_dirty = true;
    emit damaged(region);
}

void ShellWidget::renderRegion(QImage &image, const QRegion &region)
{
    if (!region.isEmpty()) {
        QPainter painter(&image);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        for (const QRect &r : region)
            painter.fillRect(r, Qt::transparent);
    }
    // render() puts the top left of the region at the target offset, so a
    // region is drawn in place only from its own top left.
    m_rendering = true;
    render(&image, region.boundingRect().topLeft(), region, QWidget::DrawChildren);
    m_rendering = false;
}

void ShellWidget::verifyDamage(const QRegion &region)
{
    QImage whole(m_image.size(), m_image.format());
    whole.setDevicePixelRatio(m_image.devicePixelRatio());
    whole.fill(Qt::transparent);
    renderRegion(whole, QRegion());

    QRect wrong;
    for (int y = 0; y < whole.height(); ++y) {
        const auto *expected = reinterpret_cast<const quint32 *>(whole.constScanLine(y));
        const auto *actual = reinterpret_cast<const quint32 *>(m_image.constScanLine(y));
        for (int x = 0; x < whole.width(); ++x) {
            if (expected[x] != actual[x])
                wrong |= QRect(x, y, 1, 1);
        }
    }
    if (wrong.isNull())
        return;
    qWarning() << "B.QS shell damage missed" << wrong << "in" << metaObject()->className()
               << "- re-rendered" << region;
    m_image = whole;
    m_revisionDamage = QRegion(m_image.rect());
}

} // namespace bqs::shell
