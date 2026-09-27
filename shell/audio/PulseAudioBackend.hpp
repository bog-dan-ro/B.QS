#pragma once

#include "shell/audio/AudioBackend.hpp"

#include <pulse/pulseaudio.h>
#include <pulse/glib-mainloop.h>

#include <QHash>
#include <QPointer>
#include <QTimer>

namespace bqs::audio {

class PulseAudioBackend final : public AudioBackend
{
    Q_OBJECT

public:
    explicit PulseAudioBackend(QObject *parent = nullptr);
    ~PulseAudioBackend() override;

    bool isConnected() const override { return m_connected; }

    QList<AudioDevice> sinks() const override;
    QList<AudioDevice> sources() const override;
    QList<AudioStream> streams() const override;

    QString defaultSinkName() const override { return m_defaultSinkName; }
    QString defaultSourceName() const override { return m_defaultSourceName; }

    void setDeviceVolume(const QString &name, bool isSink, qreal volume) override;
    void setDeviceMuted(const QString &name, bool isSink, bool muted) override;
    void setDefaultDevice(const QString &name, bool isSink) override;

    void setStreamVolume(uint32_t index, qreal volume) override;
    void setStreamMuted(uint32_t index, bool muted) override;

private:
    void initContext();
    void cleanup();
    void refreshAll();
    void scheduleReconnect();

    static void onStateCallback(pa_context *c, void *userdata);
    static void onSubscribeCallback(pa_context *c, pa_subscription_event_type_t t, uint32_t idx, void *userdata);
    static void onServerInfoCallback(pa_context *c, const pa_server_info *i, void *userdata);
    static void onSinkInfoCallback(pa_context *c, const pa_sink_info *i, int eol, void *userdata);
    static void onSourceInfoCallback(pa_context *c, const pa_source_info *i, int eol, void *userdata);
    static void onSinkInputInfoCallback(pa_context *c, const pa_sink_input_info *i, int eol, void *userdata);

    void handleState(pa_context_state_t state);
    void handleSubscribe(pa_subscription_event_type_t t, uint32_t idx);
    void handleServerInfo(const pa_server_info *i);
    void handleSinkInfo(const pa_sink_info *i, int eol);
    void handleSourceInfo(const pa_source_info *i, int eol);
    void handleSinkInputInfo(const pa_sink_input_info *i, int eol);

    pa_glib_mainloop *m_mainloop = nullptr;
    pa_mainloop_api *m_api = nullptr;
    pa_context *m_context = nullptr;
    QTimer *m_reconnectTimer = nullptr;

    bool m_connected = false;
    QString m_defaultSinkName;
    QString m_defaultSourceName;

    QHash<QString, AudioDevice> m_sinks;
    QHash<QString, AudioDevice> m_sources;
    QHash<uint32_t, AudioStream> m_streams;

    // Temporary lists during enumeration
    QHash<QString, AudioDevice> m_pendingSinks;
    QHash<QString, AudioDevice> m_pendingSources;
    QHash<uint32_t, AudioStream> m_pendingStreams;
};

} // namespace bqs::audio
