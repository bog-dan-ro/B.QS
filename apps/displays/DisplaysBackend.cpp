#include "apps/displays/DisplaysBackend.hpp"

#include "settings/SettingsBus.hpp"

#include <QDBusReply>

namespace bqs::preferences {

BusDisplaysBackend::BusDisplaysBackend(QObject *parent)
    : DisplaysBackend(parent),
      m_displays(settings::bus::service, settings::bus::displaysPath, settings::bus::displaysInterface)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    const auto relay = [&bus, this](const char *name, const char *signal) {
        bus.connect(settings::bus::service, settings::bus::displaysPath, settings::bus::displaysInterface,
                    QLatin1StringView(name), this, signal);
    };
    relay("Changed", SIGNAL(changed()));
    relay("PreviewChanged", SIGNAL(previewChanged()));
    relay("RecoveryFailed", SIGNAL(recoveryFailed(QString)));
}

bool BusDisplaysBackend::isConnected() const
{
    return m_displays.isValid();
}

QString BusDisplaysBackend::call(const QString &method, const QVariantList &arguments)
{
    const QDBusReply<QString> reply = m_displays.callWithArgumentList(QDBus::Block, method, arguments);
    return reply.isValid() ? reply.value() : tr("B.QS did not answer: %1").arg(reply.error().message());
}

QList<settings::Screen> BusDisplaysBackend::screens()
{
    const QDBusReply<QString> reply = m_displays.call(QStringLiteral("Screens"));
    return reply.isValid() ? settings::screensFromJson(reply.value()) : QList<settings::Screen>();
}

QString BusDisplaysBackend::preview(const QList<settings::ScreenConfiguration> &configurations)
{
    return call(QStringLiteral("Preview"), {settings::configurationsToJson(configurations)});
}

QString BusDisplaysBackend::confirm()
{
    return call(QStringLiteral("Confirm"));
}

QString BusDisplaysBackend::revert()
{
    return call(QStringLiteral("Revert"));
}

bool BusDisplaysBackend::previewPending()
{
    const QDBusReply<bool> reply = m_displays.call(QStringLiteral("PreviewPending"));
    return reply.isValid() && reply.value();
}

int BusDisplaysBackend::secondsRemaining()
{
    const QDBusReply<int> reply = m_displays.call(QStringLiteral("SecondsRemaining"));
    return reply.isValid() ? reply.value() : 0;
}

} // namespace bqs::preferences
