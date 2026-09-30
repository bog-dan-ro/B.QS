#pragma once

#include "shell/audio/AudioBackend.hpp"
#include "shell/audio/AudioTypes.hpp"

#include <QObject>
#include <QPointer>
#include <QSettings>

namespace bqs::audio {

class AudioService : public QObject
{
    Q_OBJECT

public:
    explicit AudioService(AudioBackend *backend = nullptr, QObject *parent = nullptr);
    ~AudioService() override = default;

    static AudioService *instance();

    AudioBackend *backend() const { return m_backend; }
    void setBackend(AudioBackend *backend);

    void setSettings(QSettings *settings);
    QSettings *settings() const { return m_customSettings; }

    bool overdriveEnabled() const { return m_overdriveEnabled; }
    void setOverdriveEnabled(bool enabled);

    AudioDevice defaultSink() const;
    AudioDevice defaultSource() const;

    qreal defaultSinkVolume() const;
    bool isDefaultSinkMuted() const;

    void stepDefaultSinkVolume(qreal delta);
    void toggleDefaultSinkMute();

    void setSinkVolume(const QString &name, qreal volume);
    void setSinkMuted(const QString &name, bool muted);
    void setDefaultSink(const QString &name);

    void setSourceVolume(const QString &name, qreal volume);
    void setSourceMuted(const QString &name, bool muted);
    void setDefaultSource(const QString &name);

    void setStreamVolume(uint32_t index, qreal volume);
    void setStreamMuted(uint32_t index, bool muted);

    QList<AudioDevice> sinks() const;
    QList<AudioDevice> sources() const;
    QList<AudioStream> streams() const;

Q_SIGNALS:
    void defaultSinkChanged(const bqs::audio::AudioDevice &sink);
    void defaultSourceChanged(const bqs::audio::AudioDevice &source);
    void devicesChanged();
    void streamsChanged();
    void volumeChanged(const QString &name, bool isSink, qreal volume, bool muted);
    void streamVolumeChanged(uint32_t index, qreal volume, bool muted);
    void overdriveChanged(bool enabled);

private:
    void loadSettings();
    void saveSettings() const;
    void connectBackend();

    QPointer<AudioBackend> m_backend;
    QSettings *m_customSettings = nullptr;
    bool m_overdriveEnabled = false;
};

} // namespace bqs::audio
