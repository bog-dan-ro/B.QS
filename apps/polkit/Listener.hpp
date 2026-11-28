#pragma once

#include <polkitqt1-agent-listener.h>

#include <QQueue>
#include <QPointer>

namespace bqs::polkit {

class AuthDialog;

/*!
 * B.QS's polkit authentication agent.
 *
 * polkitd calls initiateAuthentication() when an action needs an administrator
 * (udisks mounting a disk is the case this was written for); this answers it
 * with an AuthDialog and runs the PAM conversation through polkit's
 * PolkitAgentSession. One request is shown at a time, the rest wait their turn:
 * a second dialog on top of the first would hide which one the password is for.
 */
class Listener final : public PolkitQt1::Agent::Listener
{
    Q_OBJECT

public:
    //! Wrong password attempts before the request is given up.
    static constexpr int kMaxAttempts = 3;

    explicit Listener(AuthDialog *dialog, QObject *parent = nullptr);

public Q_SLOTS:
    void initiateAuthentication(const QString &actionId, const QString &message, const QString &iconName,
                                const PolkitQt1::Details &details, const QString &cookie,
                                const PolkitQt1::Identity::List &identities,
                                PolkitQt1::Agent::AsyncResult *result) override;
    bool initiateAuthenticationFinish() override;
    void cancelAuthentication() override;

private:
    struct Request
    {
        QString actionId;
        QString message;
        QString iconName;
        QStringList details;
        QString cookie;
        PolkitQt1::Identity::List identities;
        PolkitQt1::Agent::AsyncResult *result = nullptr;
    };

    void startNext();
    void startSession();
    void dropSession(bool cancel);
    void finish(bool gained, bool cancelSession);
    void userCancelled();
    void identityChosen(int index);
    static QString displayName(PolkitQt1::Identity identity);

    AuthDialog *m_dialog;
    QQueue<Request> m_pending;
    bool m_active = false;
    Request m_current;
    int m_identity = 0;
    int m_attempts = 0;
    QPointer<PolkitQt1::Agent::Session> m_session;
};

} // namespace bqs::polkit
