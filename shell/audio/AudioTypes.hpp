#pragma once

#include <QString>
#include <QtGlobal>

namespace bqs::audio {

struct AudioDevice
{
    uint32_t index = 0;
    QString name;
    QString description;
    bool isSink = true; // true = output sink, false = input source
    qreal volume = 1.0; // 0.0 to 1.5 (1.0 = 100%)
    bool muted = false;
    bool isDefault = false;
    int channels = 2;
    QString iconName;

    bool isValid() const { return !name.isEmpty(); }
};

struct AudioStream
{
    uint32_t index = 0;
    QString name;
    QString appName;
    QString iconName;
    qreal volume = 1.0;
    bool muted = false;
    uint32_t sinkIndex = 0;
    int channels = 2;

    bool isValid() const { return index != 0 || !name.isEmpty(); }
};

} // namespace bqs::audio
