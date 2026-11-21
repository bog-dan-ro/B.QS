#include "apps/backgrounds/DesktopBackend.hpp"

#include "settings/ScreenSettings.hpp"
#include "settings/SettingsBus.hpp"

#include <QDBusReply>

namespace bqs::preferences {

BusDesktopBackend::BusDesktopBackend(QObject *parent)
    : DesktopBackend(parent),
      m_desktop(settings::bus::service, settings::bus::desktopPath, settings::bus::desktopInterface),
      m_displays(settings::bus::service, settings::bus::displaysPath, settings::bus::displaysInterface)
{
    QDBusConnection::sessionBus().connect(settings::bus::service, settings::bus::desktopPath,
                                          settings::bus::desktopInterface, QStringLiteral("Changed"), this,
                                          SIGNAL(changed()));
}

bool BusDesktopBackend::isConnected() const
{
    return m_desktop.isValid();
}

settings::DesktopSettings BusDesktopBackend::settings()
{
    const QDBusReply<QVariantMap> reply = m_desktop.call(QStringLiteral("Settings"));
    // Without B.QS, show what it will use when it starts.
    return reply.isValid() ? settings::DesktopSettings::fromVariantMap(reply.value())
                           : settings::DesktopSettings::load();
}

QString BusDesktopBackend::apply(const settings::DesktopSettings &settings)
{
    const QDBusReply<QString> reply = m_desktop.call(QStringLiteral("Apply"), settings.toVariantMap());
    if (reply.isValid())
        return reply.value();
    // Without B.QS, save what it will use when it starts.
    QString error;
    if (!settings.validate(&error) || !settings.save({}, &error))
        return error;
    return {};
}

QSize BusDesktopBackend::screenSize()
{
    const QDBusReply<QString> reply = m_displays.call(QStringLiteral("Screens"));
    if (reply.isValid()) {
        for (const settings::Screen &screen : settings::screensFromJson(reply.value())) {
            if (screen.configuration.enabled && screen.configuration.primary)
                return screen.configuration.geometry().size();
        }
    }
    return {1920, 1080};
}

} // namespace bqs::preferences
