#include "shell/audio/AudioService.hpp"
#include "shell/audio/MockAudioBackend.hpp"

#ifdef BQS_HAVE_PULSEAUDIO
#include "shell/audio/PulseAudioBackend.hpp"
#endif

#include <QSettings>

namespace bqs::audio {

namespace {

constexpr char kSettingsGroup[] = "Audio";
constexpr char kSettingsOverdriveKey[] = "Audio/Overdrive";

} // namespace

AudioService::AudioService(AudioBackend *backend, QObject *parent)
    : QObject(parent), m_backend(backend)
{
    if (!m_backend) {
#ifdef BQS_HAVE_PULSEAUDIO
        m_backend = new PulseAudioBackend(this);
#else
        m_backend = new MockAudioBackend(this);
#endif
    } else {
        m_backend->setParent(this);
    }

    loadSettings();
    connectBackend();
}

AudioService *AudioService::instance()
{
    static AudioService s_instance;
    return &s_instance;
}

void AudioService::setBackend(AudioBackend *backend)
{
    if (m_backend == backend)
        return;

    if (m_backend && m_backend->parent() == this)
        delete m_backend;

    m_backend = backend;
    if (m_backend)
        m_backend->setParent(this);

    connectBackend();
    emit devicesChanged();
    emit streamsChanged();
    emit defaultSinkChanged(defaultSink());
    emit defaultSourceChanged(defaultSource());
}

void AudioService::connectBackend()
{
    if (!m_backend)
        return;

    connect(m_backend, &AudioBackend::devicesChanged, this, [this] {
        emit devicesChanged();
        emit defaultSinkChanged(defaultSink());
        emit defaultSourceChanged(defaultSource());
    });
    connect(m_backend, &AudioBackend::streamsChanged, this, &AudioService::streamsChanged);
    connect(m_backend, &AudioBackend::defaultSinkChanged, this, [this] {
        emit defaultSinkChanged(defaultSink());
    });
    connect(m_backend, &AudioBackend::defaultSourceChanged, this, [this] {
        emit defaultSourceChanged(defaultSource());
    });
    connect(m_backend, &AudioBackend::deviceVolumeChanged, this, &AudioService::volumeChanged);
    connect(m_backend, &AudioBackend::streamVolumeChanged, this, &AudioService::streamVolumeChanged);
}

void AudioService::setSettings(QSettings *settings)
{
    m_customSettings = settings;
    loadSettings();
}

void AudioService::loadSettings()
{
    if (m_customSettings) {
        m_overdriveEnabled = m_customSettings->value(QLatin1String(kSettingsOverdriveKey), false).toBool();
    } else if (qEnvironmentVariableIsSet("BQS_SETTINGS_FILE")) {
        QSettings settings(qEnvironmentVariable("BQS_SETTINGS_FILE"), QSettings::IniFormat);
        m_overdriveEnabled = settings.value(QLatin1String(kSettingsOverdriveKey), false).toBool();
    } else {
        QSettings settings(QStringLiteral("BQS"), QStringLiteral("B.QS"));
        m_overdriveEnabled = settings.value(QLatin1String(kSettingsOverdriveKey), false).toBool();
    }
}

void AudioService::saveSettings() const
{
    if (m_customSettings) {
        m_customSettings->setValue(QLatin1String(kSettingsOverdriveKey), m_overdriveEnabled);
        m_customSettings->sync();
    } else if (qEnvironmentVariableIsSet("BQS_SETTINGS_FILE")) {
        QSettings settings(qEnvironmentVariable("BQS_SETTINGS_FILE"), QSettings::IniFormat);
        settings.setValue(QLatin1String(kSettingsOverdriveKey), m_overdriveEnabled);
        settings.sync();
    } else {
        QSettings settings(QStringLiteral("BQS"), QStringLiteral("B.QS"));
        settings.setValue(QLatin1String(kSettingsOverdriveKey), m_overdriveEnabled);
        settings.sync();
    }
}

void AudioService::setOverdriveEnabled(bool enabled)
{
    if (m_overdriveEnabled == enabled)
        return;
    m_overdriveEnabled = enabled;
    saveSettings();

    // If disabled and any volume is > 1.0, clamp down
    if (!enabled) {
        for (const AudioDevice &sink : sinks()) {
            if (sink.volume > 1.0)
                setSinkVolume(sink.name, 1.0);
        }
    }

    emit overdriveChanged(enabled);
}

AudioDevice AudioService::defaultSink() const
{
    if (!m_backend)
        return {};
    const QString defName = m_backend->defaultSinkName();
    const QList<AudioDevice> sinkList = m_backend->sinks();
    for (const AudioDevice &dev : sinkList) {
        if (dev.name == defName)
            return dev;
    }
    return sinkList.isEmpty() ? AudioDevice{} : sinkList.first();
}

AudioDevice AudioService::defaultSource() const
{
    if (!m_backend)
        return {};
    const QString defName = m_backend->defaultSourceName();
    const QList<AudioDevice> sourceList = m_backend->sources();
    for (const AudioDevice &dev : sourceList) {
        if (dev.name == defName)
            return dev;
    }
    return sourceList.isEmpty() ? AudioDevice{} : sourceList.first();
}

qreal AudioService::defaultSinkVolume() const
{
    const AudioDevice sink = defaultSink();
    return sink.isValid() ? sink.volume : 0.0;
}

bool AudioService::isDefaultSinkMuted() const
{
    const AudioDevice sink = defaultSink();
    return sink.isValid() ? sink.muted : false;
}

void AudioService::stepDefaultSinkVolume(qreal delta)
{
    const AudioDevice sink = defaultSink();
    if (!sink.isValid())
        return;

    const qreal maxVol = m_overdriveEnabled ? 1.5 : 1.0;
    qreal newVol = std::clamp(sink.volume + delta, 0.0, maxVol);

    if (sink.muted && delta > 0.0) {
        setSinkMuted(sink.name, false);
    }
    setSinkVolume(sink.name, newVol);
}

void AudioService::toggleDefaultSinkMute()
{
    const AudioDevice sink = defaultSink();
    if (!sink.isValid())
        return;
    setSinkMuted(sink.name, !sink.muted);
}

void AudioService::setSinkVolume(const QString &name, qreal volume)
{
    if (m_backend)
        m_backend->setDeviceVolume(name, true, volume);
}

void AudioService::setSinkMuted(const QString &name, bool muted)
{
    if (m_backend)
        m_backend->setDeviceMuted(name, true, muted);
}

void AudioService::setDefaultSink(const QString &name)
{
    if (m_backend)
        m_backend->setDefaultDevice(name, true);
}

void AudioService::setSourceVolume(const QString &name, qreal volume)
{
    if (m_backend)
        m_backend->setDeviceVolume(name, false, volume);
}

void AudioService::setSourceMuted(const QString &name, bool muted)
{
    if (m_backend)
        m_backend->setDeviceMuted(name, false, muted);
}

void AudioService::setDefaultSource(const QString &name)
{
    if (m_backend)
        m_backend->setDefaultDevice(name, false);
}

void AudioService::setStreamVolume(uint32_t index, qreal volume)
{
    if (m_backend)
        m_backend->setStreamVolume(index, volume);
}

void AudioService::setStreamMuted(uint32_t index, bool muted)
{
    if (m_backend)
        m_backend->setStreamMuted(index, muted);
}

QList<AudioDevice> AudioService::sinks() const
{
    return m_backend ? m_backend->sinks() : QList<AudioDevice>{};
}

QList<AudioDevice> AudioService::sources() const
{
    return m_backend ? m_backend->sources() : QList<AudioDevice>{};
}

QList<AudioStream> AudioService::streams() const
{
    return m_backend ? m_backend->streams() : QList<AudioStream>{};
}

} // namespace bqs::audio
