#include "shell/audio/MockAudioBackend.hpp"

namespace bqs::audio {

MockAudioBackend::MockAudioBackend(QObject *parent) : AudioBackend(parent)
{
}

void MockAudioBackend::setConnected(bool connected)
{
    if (m_connected == connected)
        return;
    m_connected = connected;
    emit connectionChanged(connected);
}

void MockAudioBackend::setDeviceVolume(const QString &name, bool isSink, qreal volume)
{
    QList<AudioDevice> &list = isSink ? m_sinks : m_sources;
    for (AudioDevice &dev : list) {
        if (dev.name == name) {
            dev.volume = qBound(0.0, volume, 1.5);
            emit deviceVolumeChanged(name, isSink, dev.volume, dev.muted);
            emit devicesChanged();
            return;
        }
    }
}

void MockAudioBackend::setDeviceMuted(const QString &name, bool isSink, bool muted)
{
    QList<AudioDevice> &list = isSink ? m_sinks : m_sources;
    for (AudioDevice &dev : list) {
        if (dev.name == name) {
            dev.muted = muted;
            emit deviceVolumeChanged(name, isSink, dev.volume, dev.muted);
            emit devicesChanged();
            return;
        }
    }
}

void MockAudioBackend::setDefaultDevice(const QString &name, bool isSink)
{
    if (isSink) {
        if (m_defaultSinkName == name)
            return;
        m_defaultSinkName = name;
        for (AudioDevice &dev : m_sinks)
            dev.isDefault = (dev.name == name);
        emit defaultSinkChanged(name);
        emit devicesChanged();
    } else {
        if (m_defaultSourceName == name)
            return;
        m_defaultSourceName = name;
        for (AudioDevice &dev : m_sources)
            dev.isDefault = (dev.name == name);
        emit defaultSourceChanged(name);
        emit devicesChanged();
    }
}

void MockAudioBackend::setStreamVolume(uint32_t index, qreal volume)
{
    for (AudioStream &st : m_streams) {
        if (st.index == index) {
            st.volume = qBound(0.0, volume, 1.5);
            emit streamVolumeChanged(index, st.volume, st.muted);
            emit streamsChanged();
            return;
        }
    }
}

void MockAudioBackend::setStreamMuted(uint32_t index, bool muted)
{
    for (AudioStream &st : m_streams) {
        if (st.index == index) {
            st.muted = muted;
            emit streamVolumeChanged(index, st.volume, st.muted);
            emit streamsChanged();
            return;
        }
    }
}

void MockAudioBackend::addSink(const AudioDevice &sink)
{
    AudioDevice dev = sink;
    dev.isSink = true;
    if (m_sinks.isEmpty() || dev.isDefault) {
        m_defaultSinkName = dev.name;
        dev.isDefault = true;
    }
    m_sinks.append(dev);
    emit devicesChanged();
    if (dev.isDefault)
        emit defaultSinkChanged(dev.name);
}

void MockAudioBackend::removeSink(const QString &name)
{
    const int count = m_sinks.removeIf([&name](const AudioDevice &d) { return d.name == name; });
    if (count > 0) {
        if (m_defaultSinkName == name) {
            m_defaultSinkName = m_sinks.isEmpty() ? QString() : m_sinks.first().name;
            if (!m_sinks.isEmpty())
                m_sinks.first().isDefault = true;
            emit defaultSinkChanged(m_defaultSinkName);
        }
        emit devicesChanged();
    }
}

void MockAudioBackend::addSource(const AudioDevice &source)
{
    AudioDevice dev = source;
    dev.isSink = false;
    if (m_sources.isEmpty() || dev.isDefault) {
        m_defaultSourceName = dev.name;
        dev.isDefault = true;
    }
    m_sources.append(dev);
    emit devicesChanged();
    if (dev.isDefault)
        emit defaultSourceChanged(dev.name);
}

void MockAudioBackend::removeSource(const QString &name)
{
    const int count = m_sources.removeIf([&name](const AudioDevice &d) { return d.name == name; });
    if (count > 0) {
        if (m_defaultSourceName == name) {
            m_defaultSourceName = m_sources.isEmpty() ? QString() : m_sources.first().name;
            if (!m_sources.isEmpty())
                m_sources.first().isDefault = true;
            emit defaultSourceChanged(m_defaultSourceName);
        }
        emit devicesChanged();
    }
}

void MockAudioBackend::addStream(const AudioStream &stream)
{
    m_streams.append(stream);
    emit streamsChanged();
}

void MockAudioBackend::removeStream(uint32_t index)
{
    if (m_streams.removeIf([index](const AudioStream &s) { return s.index == index; }) > 0)
        emit streamsChanged();
}

void MockAudioBackend::reset()
{
    m_sinks.clear();
    m_sources.clear();
    m_streams.clear();
    m_defaultSinkName.clear();
    m_defaultSourceName.clear();
    emit devicesChanged();
    emit streamsChanged();
}

} // namespace bqs::audio
