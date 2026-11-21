#include "shell/SettingsService.hpp"

#include "platform/DisplayManager.hpp"
#include "settings/ScreenSettings.hpp"
#include "settings/SettingsBus.hpp"
#include "shell/Desktop.hpp"

#include <QDBusConnection>
#include <QDebug>

namespace bqs::shell {
namespace {

settings::ScreenMode toScreenMode(const QWaylandOutputMode &mode)
{
    return {mode.size(), mode.refreshRate()};
}

settings::ScreenConfiguration toScreenConfiguration(const platform::DisplayConfiguration &configuration)
{
    return {configuration.id, toScreenMode(configuration.mode), configuration.position, configuration.dpi,
            configuration.enabled, configuration.primary};
}

platform::DisplayConfiguration fromScreenConfiguration(const settings::ScreenConfiguration &configuration)
{
    platform::DisplayConfiguration result;
    result.id = configuration.id;
    result.mode = QWaylandOutputMode(configuration.mode.size, configuration.mode.refreshRate);
    result.position = configuration.position;
    result.dpi = configuration.dpi;
    result.enabled = configuration.enabled;
    result.primary = configuration.primary;
    return result;
}

} // namespace

DesktopService::DesktopService(Desktop *desktop, QObject *parent) : QObject(parent), m_desktop(desktop)
{
    connect(desktop, &Desktop::changed, this, &DesktopService::Changed);
}

QVariantMap DesktopService::Settings() const
{
    return m_desktop->options().toVariantMap();
}

QString DesktopService::Apply(const QVariantMap &settings)
{
    QString error;
    return m_desktop->apply(settings::DesktopSettings::fromVariantMap(settings), &error) ? QString() : error;
}

DisplayService::DisplayService(platform::DisplayManager *manager, QObject *parent)
    : QObject(parent), m_manager(manager)
{
    connect(manager, &platform::DisplayManager::changed, this, &DisplayService::Changed);
    connect(manager, &platform::DisplayManager::previewChanged, this, &DisplayService::PreviewChanged);
    connect(manager, &platform::DisplayManager::recoveryFailed, this, &DisplayService::RecoveryFailed);
}

QString DisplayService::Screens() const
{
    QList<settings::Screen> screens;
    for (const platform::Display &display : m_manager->displays()) {
        settings::Screen screen;
        screen.configuration = toScreenConfiguration(display.configuration);
        screen.description = display.description;
        screen.physicalSize = display.physicalSize;
        for (const QWaylandOutputMode &mode : display.modes)
            screen.modes.append(toScreenMode(mode));
        screen.resizable = display.resizable;
        screens.append(screen);
    }
    return settings::screensToJson(screens);
}

QString DisplayService::Preview(const QString &configurations)
{
    platform::DisplayManager::Configurations requested;
    for (const settings::ScreenConfiguration &configuration : settings::configurationsFromJson(configurations))
        requested.append(fromScreenConfiguration(configuration));
    QString error;
    return m_manager->preview(requested, &error) ? QString() : error;
}

QString DisplayService::Confirm()
{
    QString error;
    return m_manager->confirm(&error) ? QString() : error;
}

QString DisplayService::Revert()
{
    QString error;
    return m_manager->revert(&error) ? QString() : error;
}

bool DisplayService::PreviewPending() const
{
    return m_manager->previewPending();
}

int DisplayService::SecondsRemaining() const
{
    return m_manager->secondsRemaining();
}

bool exportSettingsService(QObject *object, const QString &path)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        qInfo().noquote() << "B.QS has no session bus; the preference applications cannot reach it";
        return false;
    }
    if (!bus.registerObject(path, object, QDBusConnection::ExportScriptableSlots | QDBusConnection::ExportScriptableSignals)) {
        qInfo().noquote() << "B.QS could not export" << path << "on the session bus; another B.QS has it";
        return false;
    }
    // Both services share the name; asking for it again while owning it is harmless.
    if (!bus.registerService(settings::bus::service))
        qInfo().noquote() << "B.QS could not own" << settings::bus::service << "on the session bus";
    return true;
}

void withdrawSettingsService(const QString &path)
{
    QDBusConnection::sessionBus().unregisterObject(path);
}

} // namespace bqs::shell
