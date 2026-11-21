#include "apps/common/PreferencesApplication.hpp"

#include "settings/DesktopSettings.hpp"
#include "shell/applications/ApplicationIcon.hpp"

#include <QApplication>
#include <QDBusConnection>
#include <QDebug>

#ifdef BQS_HAVE_STYLE
#  include <bqs/style/BQSStyle.hpp>
#endif

namespace bqs::preferences {

bool setUpPreferencesApplication(QApplication &app, const QString &desktopId, const QString &name)
{
#ifdef BQS_HAVE_STYLE
    app.setStyle(new bqs::style::BQSStyle);
    app.setPalette(app.style()->standardPalette());
#endif
    QCoreApplication::setOrganizationName(QStringLiteral("BQS"));
    QCoreApplication::setApplicationName(name);
    QGuiApplication::setApplicationDisplayName(name);
    QGuiApplication::setDesktopFileName(desktopId);
    shell::configureApplicationIconTheme(settings::DesktopSettings::load().iconTheme);

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return true;
    // One window per preference application, like Haiku's.
    const QString unique = QStringLiteral("org.bqs.Preferences.") + name;
    if (!bus.registerService(unique)) {
        qInfo().noquote() << name << "is already running";
        return false;
    }
    return true;
}

} // namespace bqs::preferences
