#include "apps/polkit/Listener.hpp"

#include "apps/polkit/AuthDialog.hpp"

#include <polkitqt1-details.h>
#include <polkitqt1-identity.h>

#include <QDebug>

#include <pwd.h>
#include <unistd.h>

namespace bqs::polkit {

using PolkitQt1::Agent::Session;

Listener::Listener(AuthDialog *dialog, QObject *parent) : PolkitQt1::Agent::Listener(parent), m_dialog(dialog)
{
    connect(m_dialog, &AuthDialog::cancelled, this, &Listener::userCancelled);
    connect(m_dialog, &AuthDialog::identityChosen, this, &Listener::identityChosen);
    connect(m_dialog, &AuthDialog::responseEntered, this, [this](const QString &response) {
        // Only that an answer was sent, never what it was.
        qInfo().noquote() << "authentication response sent," << response.size() << "characters";
        if (m_session)
            m_session->setResponse(response);
    });
}

QString Listener::displayName(PolkitQt1::Identity identity)
{
    if (identity.toString().startsWith(QLatin1String("unix-user:"))) {
        const uid_t uid = identity.toUnixUserIdentity().uid();
        if (const passwd *entry = getpwuid(uid))
            return QString::fromLocal8Bit(entry->pw_name);
    }
    // unix-group:..., or a uid with no passwd entry: polkit's own spelling is all there is.
    return identity.toString();
}

void Listener::initiateAuthentication(const QString &actionId, const QString &message, const QString &iconName,
                                      const PolkitQt1::Details &details, const QString &cookie,
                                      const PolkitQt1::Identity::List &identities,
                                      PolkitQt1::Agent::AsyncResult *result)
{
    if (identities.isEmpty()) {
        // Nobody can authorize this: report it rather than leave polkitd waiting.
        qWarning().noquote() << "polkit offered no identity for" << actionId;
        result->setError(tr("No identity can authorize this action"));
        return;
    }

    Request request{ actionId, message, iconName, {}, cookie, identities, result };
    // The details are polkit's own key/value pairs; "polkit.*" ones are bookkeeping
    // (the message and icon, which arrive as arguments), not something to show.
    const QStringList keys = details.keys();
    for (const QString &key : keys) {
        if (!key.startsWith(QLatin1String("polkit.")))
            request.details.append(key + QLatin1String(": ") + details.lookup(key));
    }
    m_pending.enqueue(request);
    if (!m_active)
        startNext();
}

bool Listener::initiateAuthenticationFinish()
{
    // polkit asks once the request completed; the outcome travelled through the Session.
    return true;
}

void Listener::cancelAuthentication()
{
    // polkitd withdrew the request (the asking program went away, or timed out).
    // Our result must not be completed a second time, so only tidy up.
    if (!m_active)
        return;
    dropSession(true);
    m_dialog->dismiss();
    m_active = false;
    startNext();
}

void Listener::startNext()
{
    if (m_pending.isEmpty()) {
        m_active = false;
        return;
    }
    m_active = true;
    m_current = m_pending.dequeue();
    m_attempts = 0;

    // Prefer the user already logged in when they are among the offered
    // identities - the usual "enter your own password" case - else the first.
    m_identity = 0;
    QStringList names;
    for (qsizetype i = 0; i < m_current.identities.size(); ++i) {
        names.append(displayName(m_current.identities.at(i)));
        if (m_current.identities.at(i).toString() == PolkitQt1::UnixUserIdentity(getuid()).toString())
            m_identity = i;
    }
    m_dialog->setRequest(m_current.message, m_current.actionId, m_current.iconName);
    m_dialog->setDetails(m_current.details);
    m_dialog->setIdentities(names, m_identity);
    m_dialog->show();
    m_dialog->raise();
    m_dialog->activateWindow();
    startSession();
}

void Listener::startSession()
{
    dropSession(true);
    auto *session = new Session(m_current.identities.at(m_identity), m_current.cookie, m_current.result, this);
    m_session = session;
    connect(session, &Session::request, this, [this](const QString &prompt, bool echo) {
        m_dialog->setPrompt(prompt, echo);
    });
    connect(session, &Session::showInfo, this, [this](const QString &text) {
        qInfo().noquote() << "polkit info:" << text;
        m_dialog->setStatus(text, false);
    });
    connect(session, &Session::showError, this, [this](const QString &text) {
        qInfo().noquote() << "polkit error:" << text;
        m_dialog->setStatus(text, true);
    });
    connect(session, &Session::completed, this, [this, session](bool gained) {
        if (session != m_session)
            return; // an identity switch or a cancel already replaced it
        qInfo().noquote() << "polkit session completed: gained" << gained << "after attempt" << (m_attempts + 1) << "of"
                          << kMaxAttempts << "as" << displayName(m_current.identities.at(m_identity));
        if (gained) {
            finish(true, false);
            return;
        }
        if (++m_attempts >= kMaxAttempts) {
            finish(false, false);
            return;
        }
        m_dialog->setStatus(tr("Authentication failed. Try again."), true);
        startSession();
    });
    session->initiate();
}

void Listener::dropSession(bool cancel)
{
    if (!m_session)
        return;
    // Disconnect first: cancel() makes the session emit completed(false), and that
    // must not look like a failed password.
    m_session->disconnect(this);
    // A session that completed on its own has no conversation left to cancel.
    if (cancel)
        m_session->cancel();
    m_session->deleteLater();
    m_session = nullptr;
}

void Listener::finish(bool gained, bool cancelSession)
{
    dropSession(cancelSession);
    m_dialog->dismiss();
    if (!gained)
        qInfo().noquote() << "polkit authentication failed for" << m_current.actionId;
    // Completing the result is what releases polkitd - on failure too: the
    // verdict is "not authorized", which the asking program reports itself.
    m_current.result->setCompleted();
    m_active = false;
    startNext();
}

void Listener::userCancelled()
{
    if (!m_active)
        return;
    qInfo() << "authentication dialog closed by the user";
    finish(false, true);
}

void Listener::identityChosen(int index)
{
    if (!m_active || index == m_identity || index < 0 || index >= m_current.identities.size())
        return;
    m_identity = index;
    m_attempts = 0;
    m_dialog->setStatus({}, false);
    m_dialog->setBusy();
    startSession();
}

} // namespace bqs::polkit
