// bqs-polkit-agent: B.QS's polkit authentication agent. See apps/polkit/Listener.hpp.
#include "apps/polkit/AuthDialog.hpp"
#include "apps/polkit/Listener.hpp"

#include "settings/DesktopSettings.hpp"
#include "shell/applications/ApplicationIcon.hpp"

#include <polkitqt1-subject.h>

#include <QApplication>
#include <QDBusConnection>
#include <QDebug>
#include <QProcessEnvironment>

#include <unistd.h>

#ifdef BQS_HAVE_STYLE
#  include <bqs/style/BQSStyle.hpp>
#endif

namespace {

//! Exit status that tells B.QS not to start the agent again: nothing it can do will change the outcome.
constexpr int kExitCannotRegister = 2;

constexpr auto kObjectPath = "/org/bqs/PolicyKit1/AuthenticationAgent";

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
#ifdef BQS_HAVE_STYLE
    app.setStyle(new bqs::style::BQSStyle);
    app.setPalette(app.style()->standardPalette());
#endif
    QCoreApplication::setOrganizationName(QStringLiteral("BQS"));
    QCoreApplication::setApplicationName(QStringLiteral("Authentication"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Authentication"));
    QGuiApplication::setDesktopFileName(QStringLiteral("bqs-polkit-agent"));
    // The agent has no window until polkit asks for one.
    app.setQuitOnLastWindowClosed(false);
    bqs::shell::configureApplicationIconTheme(bqs::settings::DesktopSettings::load().iconTheme);

    // One agent per session: polkitd refuses a second registration for the same
    // session, so a second instance would only fail later and less clearly.
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected() && !bus.registerService(QStringLiteral("org.bqs.PolicyKit1.Agent"))) {
        qInfo() << "bqs-polkit-agent is already running";
        return 0;
    }

    bqs::polkit::AuthDialog dialog;
    bqs::polkit::Listener listener(&dialog);

    // polkitd registers an agent for a logind *session*. Ask for the session of
    // this process; where the environment names one (XDG_SESSION_ID) and the
    // process lookup finds none, try that.
    bool registered = listener.registerListener(PolkitQt1::UnixSessionSubject(static_cast<qint64>(getpid())),
                                                QString::fromLatin1(kObjectPath));
    if (!registered) {
        const QString session = QProcessEnvironment::systemEnvironment().value(QStringLiteral("XDG_SESSION_ID"));
        if (!session.isEmpty())
            registered = listener.registerListener(PolkitQt1::UnixSessionSubject(session), QString::fromLatin1(kObjectPath));
    }
    if (!registered) {
        qCritical().noquote() << "bqs-polkit-agent: polkitd did not accept the registration (its reason is the line above). "
                                 "Usual causes: another agent already holds this session, this process has no "
                                 "logind/elogind session, or polkitd is not running.";
        return kExitCannotRegister;
    }
    qInfo().noquote() << "bqs-polkit-agent registered at" << kObjectPath;
    return app.exec();
}
