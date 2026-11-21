#include "settings/ScreenSettings.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace bqs::settings {
namespace {

QJsonObject modeToJson(const ScreenMode &mode)
{
    return {{QStringLiteral("width"), mode.size.width()},
            {QStringLiteral("height"), mode.size.height()},
            {QStringLiteral("refresh"), mode.refreshRate}};
}

ScreenMode modeFromJson(const QJsonObject &object)
{
    return {QSize(object.value(QStringLiteral("width")).toInt(), object.value(QStringLiteral("height")).toInt()),
            object.value(QStringLiteral("refresh")).toInt()};
}

QJsonObject configurationToJson(const ScreenConfiguration &configuration)
{
    return {{QStringLiteral("id"), configuration.id},
            {QStringLiteral("mode"), modeToJson(configuration.mode)},
            {QStringLiteral("x"), configuration.position.x()},
            {QStringLiteral("y"), configuration.position.y()},
            {QStringLiteral("dpi"), configuration.dpi},
            {QStringLiteral("enabled"), configuration.enabled},
            {QStringLiteral("primary"), configuration.primary}};
}

ScreenConfiguration configurationFromJson(const QJsonObject &object)
{
    ScreenConfiguration configuration;
    configuration.id = object.value(QStringLiteral("id")).toString();
    configuration.mode = modeFromJson(object.value(QStringLiteral("mode")).toObject());
    configuration.position = {object.value(QStringLiteral("x")).toInt(), object.value(QStringLiteral("y")).toInt()};
    configuration.dpi = object.value(QStringLiteral("dpi")).toInt(96);
    configuration.enabled = object.value(QStringLiteral("enabled")).toBool(true);
    configuration.primary = object.value(QStringLiteral("primary")).toBool();
    return configuration;
}

QJsonArray parseArray(const QString &json)
{
    return QJsonDocument::fromJson(json.toUtf8()).array();
}

QString serialize(const QJsonArray &array)
{
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

} // namespace

QString screensToJson(const QList<Screen> &screens)
{
    QJsonArray array;
    for (const Screen &screen : screens) {
        QJsonArray modes;
        for (const ScreenMode &mode : screen.modes)
            modes.append(modeToJson(mode));
        array.append(QJsonObject{{QStringLiteral("configuration"), configurationToJson(screen.configuration)},
                                 {QStringLiteral("description"), screen.description},
                                 {QStringLiteral("physicalWidth"), screen.physicalSize.width()},
                                 {QStringLiteral("physicalHeight"), screen.physicalSize.height()},
                                 {QStringLiteral("modes"), modes},
                                 {QStringLiteral("resizable"), screen.resizable}});
    }
    return serialize(array);
}

QList<Screen> screensFromJson(const QString &json)
{
    QList<Screen> screens;
    for (const QJsonValue &value : parseArray(json)) {
        const QJsonObject object = value.toObject();
        Screen screen;
        screen.configuration = configurationFromJson(object.value(QStringLiteral("configuration")).toObject());
        screen.description = object.value(QStringLiteral("description")).toString();
        screen.physicalSize = {object.value(QStringLiteral("physicalWidth")).toInt(),
                               object.value(QStringLiteral("physicalHeight")).toInt()};
        for (const QJsonValue &mode : object.value(QStringLiteral("modes")).toArray())
            screen.modes.append(modeFromJson(mode.toObject()));
        screen.resizable = object.value(QStringLiteral("resizable")).toBool();
        screens.append(screen);
    }
    return screens;
}

QString configurationsToJson(const QList<ScreenConfiguration> &configurations)
{
    QJsonArray array;
    for (const ScreenConfiguration &configuration : configurations)
        array.append(configurationToJson(configuration));
    return serialize(array);
}

QList<ScreenConfiguration> configurationsFromJson(const QString &json)
{
    QList<ScreenConfiguration> configurations;
    for (const QJsonValue &value : parseArray(json))
        configurations.append(configurationFromJson(value.toObject()));
    return configurations;
}

} // namespace bqs::settings
