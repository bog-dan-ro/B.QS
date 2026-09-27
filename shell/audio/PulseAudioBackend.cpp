#include "shell/audio/PulseAudioBackend.hpp"

#include <QDebug>

namespace bqs::audio {

PulseAudioBackend::PulseAudioBackend(QObject *parent) : AudioBackend(parent)
{
    m_reconnectTimer = new QTimer(this);
    m_reconnectTimer->setSingleShot(true);
    connect(m_reconnectTimer, &QTimer::timeout, this, &PulseAudioBackend::initContext);

    initContext();
}

PulseAudioBackend::~PulseAudioBackend()
{
    cleanup();
}

void PulseAudioBackend::initContext()
{
    cleanup();

    m_mainloop = pa_glib_mainloop_new(nullptr);
    if (!m_mainloop) {
        scheduleReconnect();
        return;
    }

    m_api = pa_glib_mainloop_get_api(m_mainloop);
    m_context = pa_context_new(m_api, "B.QS Shell");
    if (!m_context) {
        cleanup();
        scheduleReconnect();
        return;
    }

    pa_context_set_state_callback(m_context, onStateCallback, this);
    if (pa_context_connect(m_context, nullptr, PA_CONTEXT_NOFLAGS, nullptr) < 0) {
        cleanup();
        scheduleReconnect();
    }
}

void PulseAudioBackend::cleanup()
{
    if (m_context) {
        pa_context_set_state_callback(m_context, nullptr, nullptr);
        pa_context_set_subscribe_callback(m_context, nullptr, nullptr);
        pa_context_disconnect(m_context);
        pa_context_unref(m_context);
        m_context = nullptr;
    }
    if (m_mainloop) {
        pa_glib_mainloop_free(m_mainloop);
        m_mainloop = nullptr;
    }
    m_api = nullptr;
}

void PulseAudioBackend::scheduleReconnect()
{
    if (!m_reconnectTimer->isActive())
        m_reconnectTimer->start(2000);
}

void PulseAudioBackend::onStateCallback(pa_context *c, void *userdata)
{
    auto *self = static_cast<PulseAudioBackend *>(userdata);
    self->handleState(pa_context_get_state(c));
}

void PulseAudioBackend::handleState(pa_context_state_t state)
{
    switch (state) {
    case PA_CONTEXT_READY:
        m_connected = true;
        emit connectionChanged(true);
        pa_context_set_subscribe_callback(m_context, onSubscribeCallback, this);
        pa_context_subscribe(m_context,
            static_cast<pa_subscription_mask_t>(
                PA_SUBSCRIPTION_MASK_SINK |
                PA_SUBSCRIPTION_MASK_SOURCE |
                PA_SUBSCRIPTION_MASK_SINK_INPUT |
                PA_SUBSCRIPTION_MASK_SERVER),
            nullptr, nullptr);
        refreshAll();
        break;

    case PA_CONTEXT_FAILED:
    case PA_CONTEXT_TERMINATED:
        if (m_connected) {
            m_connected = false;
            emit connectionChanged(false);
        }
        cleanup();
        scheduleReconnect();
        break;

    default:
        break;
    }
}

void PulseAudioBackend::refreshAll()
{
    if (!m_context || pa_context_get_state(m_context) != PA_CONTEXT_READY)
        return;

    m_pendingSinks.clear();
    m_pendingSources.clear();
    m_pendingStreams.clear();

    pa_context_get_server_info(m_context, onServerInfoCallback, this);
    pa_context_get_sink_info_list(m_context, onSinkInfoCallback, this);
    pa_context_get_source_info_list(m_context, onSourceInfoCallback, this);
    pa_context_get_sink_input_info_list(m_context, onSinkInputInfoCallback, this);
}

void PulseAudioBackend::onSubscribeCallback(pa_context *c, pa_subscription_event_type_t t, uint32_t idx, void *userdata)
{
    Q_UNUSED(c);
    auto *self = static_cast<PulseAudioBackend *>(userdata);
    self->handleSubscribe(t, idx);
}

void PulseAudioBackend::handleSubscribe(pa_subscription_event_type_t t, uint32_t idx)
{
    Q_UNUSED(idx);
    const auto facility = t & PA_SUBSCRIPTION_EVENT_FACILITY_MASK;

    if (facility == PA_SUBSCRIPTION_EVENT_SERVER) {
        pa_context_get_server_info(m_context, onServerInfoCallback, this);
    } else if (facility == PA_SUBSCRIPTION_EVENT_SINK) {
        m_pendingSinks.clear();
        pa_context_get_sink_info_list(m_context, onSinkInfoCallback, this);
    } else if (facility == PA_SUBSCRIPTION_EVENT_SOURCE) {
        m_pendingSources.clear();
        pa_context_get_source_info_list(m_context, onSourceInfoCallback, this);
    } else if (facility == PA_SUBSCRIPTION_EVENT_SINK_INPUT) {
        m_pendingStreams.clear();
        pa_context_get_sink_input_info_list(m_context, onSinkInputInfoCallback, this);
    }
}

void PulseAudioBackend::onServerInfoCallback(pa_context *c, const pa_server_info *i, void *userdata)
{
    Q_UNUSED(c);
    if (!i)
        return;
    auto *self = static_cast<PulseAudioBackend *>(userdata);
    self->handleServerInfo(i);
}

void PulseAudioBackend::handleServerInfo(const pa_server_info *i)
{
    const QString newSink = QString::fromUtf8(i->default_sink_name);
    const QString newSource = QString::fromUtf8(i->default_source_name);

    if (m_defaultSinkName != newSink) {
        m_defaultSinkName = newSink;
        for (auto &sink : m_sinks)
            sink.isDefault = (sink.name == m_defaultSinkName);
        emit defaultSinkChanged(m_defaultSinkName);
    }

    if (m_defaultSourceName != newSource) {
        m_defaultSourceName = newSource;
        for (auto &source : m_sources)
            source.isDefault = (source.name == m_defaultSourceName);
        emit defaultSourceChanged(m_defaultSourceName);
    }
}

void PulseAudioBackend::onSinkInfoCallback(pa_context *c, const pa_sink_info *i, int eol, void *userdata)
{
    Q_UNUSED(c);
    auto *self = static_cast<PulseAudioBackend *>(userdata);
    self->handleSinkInfo(i, eol);
}

void PulseAudioBackend::handleSinkInfo(const pa_sink_info *i, int eol)
{
    if (eol > 0) {
        m_sinks = m_pendingSinks;
        m_pendingSinks.clear();
        emit devicesChanged();
        return;
    }
    if (!i)
        return;

    AudioDevice dev;
    dev.index = i->index;
    dev.name = QString::fromUtf8(i->name);
    dev.description = i->description ? QString::fromUtf8(i->description) : dev.name;
    dev.isSink = true;
    dev.volume = static_cast<qreal>(pa_cvolume_avg(&i->volume)) / static_cast<qreal>(PA_VOLUME_NORM);
    dev.muted = (i->mute != 0);
    dev.channels = i->channel_map.channels;
    dev.isDefault = (dev.name == m_defaultSinkName);

    if (i->proplist) {
        if (const char *icon = pa_proplist_gets(i->proplist, PA_PROP_DEVICE_ICON_NAME))
            dev.iconName = QString::fromUtf8(icon);
    }

    m_pendingSinks.insert(dev.name, dev);

    // If already in m_sinks, check if volume/mute changed
    const auto existing = m_sinks.constFind(dev.name);
    if (existing != m_sinks.cend()) {
        if (!qFuzzyCompare(existing->volume, dev.volume) || existing->muted != dev.muted) {
            emit deviceVolumeChanged(dev.name, true, dev.volume, dev.muted);
        }
    }
}

void PulseAudioBackend::onSourceInfoCallback(pa_context *c, const pa_source_info *i, int eol, void *userdata)
{
    Q_UNUSED(c);
    auto *self = static_cast<PulseAudioBackend *>(userdata);
    self->handleSourceInfo(i, eol);
}

void PulseAudioBackend::handleSourceInfo(const pa_source_info *i, int eol)
{
    if (eol > 0) {
        m_sources = m_pendingSources;
        m_pendingSources.clear();
        emit devicesChanged();
        return;
    }
    if (!i)
        return;

    // Filter out monitor sources
    if (i->monitor_of_sink != PA_INVALID_INDEX)
        return;

    AudioDevice dev;
    dev.index = i->index;
    dev.name = QString::fromUtf8(i->name);
    dev.description = i->description ? QString::fromUtf8(i->description) : dev.name;
    dev.isSink = false;
    dev.volume = static_cast<qreal>(pa_cvolume_avg(&i->volume)) / static_cast<qreal>(PA_VOLUME_NORM);
    dev.muted = (i->mute != 0);
    dev.channels = i->channel_map.channels;
    dev.isDefault = (dev.name == m_defaultSourceName);

    if (i->proplist) {
        if (const char *icon = pa_proplist_gets(i->proplist, PA_PROP_DEVICE_ICON_NAME))
            dev.iconName = QString::fromUtf8(icon);
    }

    m_pendingSources.insert(dev.name, dev);

    const auto existing = m_sources.constFind(dev.name);
    if (existing != m_sources.cend()) {
        if (!qFuzzyCompare(existing->volume, dev.volume) || existing->muted != dev.muted) {
            emit deviceVolumeChanged(dev.name, false, dev.volume, dev.muted);
        }
    }
}

void PulseAudioBackend::onSinkInputInfoCallback(pa_context *c, const pa_sink_input_info *i, int eol, void *userdata)
{
    Q_UNUSED(c);
    auto *self = static_cast<PulseAudioBackend *>(userdata);
    self->handleSinkInputInfo(i, eol);
}

void PulseAudioBackend::handleSinkInputInfo(const pa_sink_input_info *i, int eol)
{
    if (eol > 0) {
        m_streams = m_pendingStreams;
        m_pendingStreams.clear();
        emit streamsChanged();
        return;
    }
    if (!i)
        return;

    AudioStream stream;
    stream.index = i->index;
    stream.name = i->name ? QString::fromUtf8(i->name) : QString();
    stream.sinkIndex = i->sink;
    stream.volume = static_cast<qreal>(pa_cvolume_avg(&i->volume)) / static_cast<qreal>(PA_VOLUME_NORM);
    stream.muted = (i->mute != 0);
    stream.channels = i->channel_map.channels;

    if (i->proplist) {
        if (const char *app = pa_proplist_gets(i->proplist, PA_PROP_APPLICATION_NAME))
            stream.appName = QString::fromUtf8(app);
        if (const char *icon = pa_proplist_gets(i->proplist, PA_PROP_APPLICATION_ICON_NAME))
            stream.iconName = QString::fromUtf8(icon);
    }
    if (stream.appName.isEmpty())
        stream.appName = stream.name;

    m_pendingStreams.insert(stream.index, stream);

    const auto existing = m_streams.constFind(stream.index);
    if (existing != m_streams.cend()) {
        if (!qFuzzyCompare(existing->volume, stream.volume) || existing->muted != stream.muted) {
            emit streamVolumeChanged(stream.index, stream.volume, stream.muted);
        }
    }
}

QList<AudioDevice> PulseAudioBackend::sinks() const
{
    return m_sinks.values();
}

QList<AudioDevice> PulseAudioBackend::sources() const
{
    return m_sources.values();
}

QList<AudioStream> PulseAudioBackend::streams() const
{
    return m_streams.values();
}

void PulseAudioBackend::setDeviceVolume(const QString &name, bool isSink, qreal volume)
{
    if (!m_context || pa_context_get_state(m_context) != PA_CONTEXT_READY)
        return;

    const auto &map = isSink ? m_sinks : m_sources;
    const auto it = map.constFind(name);
    const int channels = (it != map.cend()) ? it->channels : 2;

    const pa_volume_t paVol = static_cast<pa_volume_t>(qBound(0.0, volume * PA_VOLUME_NORM, static_cast<qreal>(PA_VOLUME_MAX)));
    pa_cvolume cv;
    pa_cvolume_set(&cv, channels, paVol);

    const QByteArray utf8Name = name.toUtf8();
    if (isSink)
        pa_context_set_sink_volume_by_name(m_context, utf8Name.constData(), &cv, nullptr, nullptr);
    else
        pa_context_set_source_volume_by_name(m_context, utf8Name.constData(), &cv, nullptr, nullptr);
}

void PulseAudioBackend::setDeviceMuted(const QString &name, bool isSink, bool muted)
{
    if (!m_context || pa_context_get_state(m_context) != PA_CONTEXT_READY)
        return;

    const QByteArray utf8Name = name.toUtf8();
    if (isSink)
        pa_context_set_sink_mute_by_name(m_context, utf8Name.constData(), muted ? 1 : 0, nullptr, nullptr);
    else
        pa_context_set_source_mute_by_name(m_context, utf8Name.constData(), muted ? 1 : 0, nullptr, nullptr);
}

void PulseAudioBackend::setDefaultDevice(const QString &name, bool isSink)
{
    if (!m_context || pa_context_get_state(m_context) != PA_CONTEXT_READY)
        return;

    const QByteArray utf8Name = name.toUtf8();
    if (isSink)
        pa_context_set_default_sink(m_context, utf8Name.constData(), nullptr, nullptr);
    else
        pa_context_set_default_source(m_context, utf8Name.constData(), nullptr, nullptr);
}

void PulseAudioBackend::setStreamVolume(uint32_t index, qreal volume)
{
    if (!m_context || pa_context_get_state(m_context) != PA_CONTEXT_READY)
        return;

    const auto it = m_streams.constFind(index);
    const int channels = (it != m_streams.cend()) ? it->channels : 2;

    const pa_volume_t paVol = static_cast<pa_volume_t>(qBound(0.0, volume * PA_VOLUME_NORM, static_cast<qreal>(PA_VOLUME_MAX)));
    pa_cvolume cv;
    pa_cvolume_set(&cv, channels, paVol);

    pa_context_set_sink_input_volume(m_context, index, &cv, nullptr, nullptr);
}

void PulseAudioBackend::setStreamMuted(uint32_t index, bool muted)
{
    if (!m_context || pa_context_get_state(m_context) != PA_CONTEXT_READY)
        return;

    pa_context_set_sink_input_mute(m_context, index, muted ? 1 : 0, nullptr, nullptr);
}

} // namespace bqs::audio
