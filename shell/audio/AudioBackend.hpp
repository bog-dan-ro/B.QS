#pragma once

#include "shell/audio/AudioTypes.hpp"

#include <QList>
#include <QObject>

namespace bqs::audio {

class AudioBackend : public QObject
{
    Q_OBJECT

public:
    explicit AudioBackend(QObject *parent = nullptr) : QObject(parent) {}
    ~AudioBackend() override = default;

    virtual bool isConnected() const = 0;

    virtual QList<AudioDevice> sinks() const = 0;
    virtual QList<AudioDevice> sources() const = 0;
    virtual QList<AudioStream> streams() const = 0;

    virtual QString defaultSinkName() const = 0;
    virtual QString defaultSourceName() const = 0;

    virtual void setDeviceVolume(const QString &name, bool isSink, qreal volume) = 0;
    virtual void setDeviceMuted(const QString &name, bool isSink, bool muted) = 0;
    virtual void setDefaultDevice(const QString &name, bool isSink) = 0;

    virtual void setStreamVolume(uint32_t index, qreal volume) = 0;
    virtual void setStreamMuted(uint32_t index, bool muted) = 0;

Q_SIGNALS:
    void connectionChanged(bool connected);
    void devicesChanged();
    void streamsChanged();
    void defaultSinkChanged(const QString &name);
    void defaultSourceChanged(const QString &name);
    void deviceVolumeChanged(const QString &name, bool isSink, qreal volume, bool muted);
    void streamVolumeChanged(uint32_t index, qreal volume, bool muted);
};

} // namespace bqs::audio
