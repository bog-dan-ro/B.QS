#pragma once

#include "shell/audio/AudioBackend.hpp"

namespace bqs::audio {

class MockAudioBackend : public AudioBackend
{
    Q_OBJECT

public:
    explicit MockAudioBackend(QObject *parent = nullptr);

    bool isConnected() const override { return m_connected; }
    void setConnected(bool connected);

    QList<AudioDevice> sinks() const override { return m_sinks; }
    QList<AudioDevice> sources() const override { return m_sources; }
    QList<AudioStream> streams() const override { return m_streams; }

    QString defaultSinkName() const override { return m_defaultSinkName; }
    QString defaultSourceName() const override { return m_defaultSourceName; }

    void setDeviceVolume(const QString &name, bool isSink, qreal volume) override;
    void setDeviceMuted(const QString &name, bool isSink, bool muted) override;
    void setDefaultDevice(const QString &name, bool isSink) override;

    void setStreamVolume(uint32_t index, qreal volume) override;
    void setStreamMuted(uint32_t index, bool muted) override;

    // Test helpers
    void addSink(const AudioDevice &sink);
    void removeSink(const QString &name);
    void addSource(const AudioDevice &source);
    void removeSource(const QString &name);
    void addStream(const AudioStream &stream);
    void removeStream(uint32_t index);
    void reset();

private:
    bool m_connected = true;
    QList<AudioDevice> m_sinks;
    QList<AudioDevice> m_sources;
    QList<AudioStream> m_streams;
    QString m_defaultSinkName;
    QString m_defaultSourceName;
};

} // namespace bqs::audio
