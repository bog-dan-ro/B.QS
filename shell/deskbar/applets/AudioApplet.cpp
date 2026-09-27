#include "shell/deskbar/applets/AudioApplet.hpp"

#include "decorations/BeLook.hpp"
#include "shell/audio/AudioIcon.hpp"

#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

namespace bqs::shell {

AudioApplet::AudioApplet(audio::AudioService *audioService, QWidget *parent)
    : DeskbarApplet(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setAccessibleName(tr("Audio Volume"));

    setAudioService(audioService ? audioService : audio::AudioService::instance());
}

void AudioApplet::setAudioService(audio::AudioService *service)
{
    if (m_audioService == service)
        return;

    if (m_audioService)
        m_audioService->disconnect(this);

    m_audioService = service;

    if (m_audioService) {
        connect(m_audioService, &audio::AudioService::defaultSinkChanged, this, [this] {
            if (!isPaused()) {
                update();
                if (m_hovered)
                    updateToolTip();
            }
        });
        connect(m_audioService, &audio::AudioService::devicesChanged, this, [this] {
            if (!isPaused()) {
                update();
                if (m_hovered)
                    updateToolTip();
            }
        });
        connect(m_audioService, &audio::AudioService::volumeChanged, this, [this](const QString &name, bool isSink) {
            if (isSink && m_audioService && name == m_audioService->defaultSink().name) {
                if (!isPaused()) {
                    update();
                    if (m_hovered)
                        updateToolTip();
                }
            }
        });
    }

    update();
}

QSize AudioApplet::sizeHint() const
{
    return QSize(20, 20);
}

void AudioApplet::onPause()
{
}

void AudioApplet::onResume()
{
    update();
}

void AudioApplet::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);

    if (m_hovered) {
        painter.fillRect(rect(), look::tint(look::deskbarTray(), 0.94));
    }

    const audio::AudioDevice defaultSink = m_audioService ? m_audioService->defaultSink() : audio::AudioDevice();
    const qreal vol = defaultSink.isValid() ? defaultSink.volume : 0.0;
    const bool muted = defaultSink.isValid() ? defaultSink.muted : true;

    AudioIcon::paintSpeaker(&painter, rect().adjusted(2, 2, -2, -2), vol, muted, look::text());
}

void AudioApplet::wheelEvent(QWheelEvent *event)
{
    if (isPaused() || !m_audioService) {
        event->ignore();
        return;
    }

    m_lastGlobalPos = event->globalPosition().toPoint();

    const int delta = event->angleDelta().y();
    if (delta != 0) {
        m_audioService->stepDefaultSinkVolume(delta > 0 ? 0.05 : -0.05);
        event->accept();
        update();
        if (m_hovered)
            updateToolTip();
    }
}

void AudioApplet::mousePressEvent(QMouseEvent *event)
{
    m_lastGlobalPos = event->globalPosition().toPoint();
    m_pressedButton = event->button();
    event->accept();
}

void AudioApplet::mouseReleaseEvent(QMouseEvent *event)
{
    m_lastGlobalPos = event->globalPosition().toPoint();
    if (m_pressedButton == event->button()) {
        if (event->button() == Qt::LeftButton) {
            emit audioManagerRequested(m_lastGlobalPos);
        } else if (event->button() == Qt::MiddleButton) {
            if (m_audioService) {
                m_audioService->toggleDefaultSinkMute();
                update();
                if (m_hovered)
                    updateToolTip();
            }
        } else if (event->button() == Qt::RightButton) {
            emit customMenuRequested(buildMenuItems(), m_lastGlobalPos, [this](int id) {
                handleMenuItemTriggered(id);
            });
        }
        event->accept();
    }
    m_pressedButton = Qt::NoButton;
}

void AudioApplet::mouseMoveEvent(QMouseEvent *event)
{
    DeskbarApplet::mouseMoveEvent(event);
    m_lastGlobalPos = event->globalPosition().toPoint();
    if (!m_hovered) {
        m_hovered = true;
        update();
    }
    updateToolTip();
}

void AudioApplet::leaveEvent(QEvent *event)
{
    DeskbarApplet::leaveEvent(event);
    if (m_hovered) {
        m_hovered = false;
        m_lastGlobalPos = QPoint();
        update();
        emit toolTipHidden();
    }
}

QString AudioApplet::toolTipTitle() const
{
    return tr("Audio Volume");
}

QString AudioApplet::toolTipDetailedText() const
{
    if (!m_audioService)
        return tr("No audio service available");

    const audio::AudioDevice sink = m_audioService->defaultSink();
    if (!sink.isValid())
        return tr("No audio output device");

    const int percent = qRound(sink.volume * 100.0);
    const QString devName = sink.description.isEmpty() ? sink.name : sink.description;

    if (sink.muted)
        return tr("%1: Muted (%2%)").arg(devName).arg(percent);

    return tr("%1: %2%").arg(devName).arg(percent);
}

QIcon AudioApplet::toolTipIcon() const
{
    const audio::AudioDevice defaultSink = m_audioService ? m_audioService->defaultSink() : audio::AudioDevice();
    const qreal vol = defaultSink.isValid() ? defaultSink.volume : 0.0;
    const bool muted = defaultSink.isValid() ? defaultSink.muted : true;
    return AudioIcon::speakerIcon(vol, muted, 20, look::text());
}

void AudioApplet::updateToolTip()
{
    QPoint anchor = m_lastGlobalPos;
    if (anchor.isNull())
        anchor = mapToGlobal(QPoint(width() / 2, height()));
    emit toolTipRequested(toolTipIcon(), toolTipTitle(), toolTipDetailedText(), anchor);
}

QList<MenuItem> AudioApplet::buildMenuItems() const
{
    QList<MenuItem> items;
    if (!m_audioService)
        return items;

    const audio::AudioDevice sink = m_audioService->defaultSink();
    const bool isMuted = sink.isValid() && sink.muted;
    const int currentPercent = sink.isValid() ? qRound(sink.volume * 100.0) : 0;

    items.append(MenuItem::action(tr("Mute"), ActionToggleMute, sink.isValid(), isMuted, 0, {}, true));
    items.append(MenuItem::divider());

    const QList<int> presetLevels = m_audioService->overdriveEnabled()
        ? QList<int>{ 25, 50, 75, 100, 150 }
        : QList<int>{ 25, 50, 75, 100 };

    for (int lvl : presetLevels) {
        items.append(MenuItem::action(QStringLiteral("%1%").arg(lvl), lvl, sink.isValid(), !isMuted && currentPercent == lvl, 0, {}, true));
    }

    items.append(MenuItem::divider());
    items.append(MenuItem::action(tr("Raise maximum volume"), ActionToggleOverdrive, true, m_audioService->overdriveEnabled(), 0, {}, true));
    items.append(MenuItem::divider());
    items.append(MenuItem::action(tr("Audio Volume..."), ActionOpenManager, true));

    return items;
}

void AudioApplet::handleMenuItemTriggered(int id)
{
    if (!m_audioService)
        return;

    switch (id) {
    case ActionToggleMute:
        m_audioService->toggleDefaultSinkMute();
        break;
    case ActionOpenManager:
        emit audioManagerRequested(mapToGlobal(QPoint(0, height())));
        break;
    case ActionToggleOverdrive:
        m_audioService->setOverdriveEnabled(!m_audioService->overdriveEnabled());
        break;
    case ActionVolume25:
    case ActionVolume50:
    case ActionVolume75:
    case ActionVolume100:
    case ActionVolume150: {
        const audio::AudioDevice sink = m_audioService->defaultSink();
        if (sink.isValid()) {
            if (sink.muted)
                m_audioService->setSinkMuted(sink.name, false);
            m_audioService->setSinkVolume(sink.name, id / 100.0);
        }
        break;
    }
    default:
        break;
    }

    update();
    if (m_hovered)
        updateToolTip();
}

} // namespace bqs::shell
