#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QProcessEnvironment>
#include <QString>

#include <functional>
#include <optional>
#include <utility>

class QSocketNotifier;

namespace bqs::shell {

class HelperSupervisor;

/*!
 * B.QS's end of B.Secret's prompt channel (B.Secret docs/protocols.md §3).
 *
 * B.QS starts bsecret-core with one end of a socketpair as its fd 3 and keeps the other end: that
 * socket is the trusted path. Only B.QS can answer the core's prompts - a PIN, a passphrase, a
 * consent - and nothing typed into them reaches a Wayland client or the core's broker. The core
 * gets fd 3 and stdin/out/err only (every other B.QS descriptor, the DRM one included, is closed
 * in the child) and an environment cut down to what it needs.
 *
 * One prompt at a time: the core waits for each answer. A core that dies is started again with a
 * new channel; a prompt it left open is withdrawn.
 */
class SecretChannel final : public QObject
{
    Q_OBJECT

public:
    // The prompt types and custodies of B.Secret's protocol (static_asserts in the .cpp keep them so).
    static constexpr uint16_t kUnlockPrompt = 0x0200;
    static constexpr uint16_t kConsentPrompt = 0x0201;
    static constexpr uint16_t kConfirmEnrolPrompt = 0x0203;
    static constexpr uint16_t kNewSecretPrompt = 0x0204;
    static constexpr uint16_t kShowSecretPrompt = 0x0205;
    //! Another program's question (askpass, pinentry): drawn apart, without B.Secret's mark.
    static constexpr uint16_t kAskPrompt = 0x0206;
    // An Ask's kinds.
    static constexpr uint8_t kAskSecret = 1;
    static constexpr uint8_t kAskNewSecret = 2; // asked twice
    static constexpr uint8_t kAskText = 3; // visible
    static constexpr uint8_t kAskConfirm = 4; // yes or no
    static constexpr uint8_t kAskMessage = 5; // one button
    static constexpr qsizetype kMaxAskAnswer = 255;
    //! A signature for ssh through B.Secret's SSH agent: answered with answerSsh().
    static constexpr uint16_t kSshSignPrompt = 0x0207;
    //! Turning single sign-on on: B.Secret's own prompt, answered with answerConsent (0 no, 1 yes).
    static constexpr uint16_t kConfirmSsoPrompt = 0x0209;
    //! The B.Secret manager's first privileged request after an unlock: may it see and change every program's
    //! secrets until they lock? B.Secret's own prompt, answered with answerConsent (0 no, 1 yes).
    static constexpr uint16_t kManagerAccessPrompt = 0x020A;
    //! One value a card operation of the B.Secret manager needs - the current PIN or PUK, a new one (asked twice),
    //! or the card's management key - answered with answerSecret. The first of an operation's prompts is its
    //! confirmation: it names the operation.
    static constexpr uint16_t kCardSecretPrompt = 0x020B;
    // Its operations and the values it asks for.
    static constexpr uint8_t kCardChangePin = 1;
    static constexpr uint8_t kCardChangePuk = 2;
    static constexpr uint8_t kCardUnblockPin = 3;
    static constexpr uint8_t kCardGenerate = 4;
    static constexpr uint8_t kCardPin = 1;
    static constexpr uint8_t kCardNewPin = 2;
    static constexpr uint8_t kCardPuk = 3;
    static constexpr uint8_t kCardNewPuk = 4;
    static constexpr uint8_t kCardManagementKey = 5;
    //! A change of what opens the vault (the manager's CustodySet): B.Secret's own prompt, every line of the change,
    //! answered with answerConsent (0 no, 1 yes).
    static constexpr uint16_t kConfirmCustodyPrompt = 0x020C;
    //! A new master key and a vault that had a recovery key: retype it (answerSecret with the key) or get a new one
    //! (answerSecret with an empty secret).
    static constexpr uint16_t kRecoveryChoicePrompt = 0x020D;
    // A ConfirmCustody line's change.
    static constexpr uint8_t kCustodyKept = 1;
    static constexpr uint8_t kCustodyAdded = 2;
    static constexpr uint8_t kCustodyRemoved = 3;
    //! A Consent prompt's answer "always for this program" (only when Prompt::always).
    static constexpr uint8_t kConsentAlways = 3;
    static constexpr uint16_t kCustodyCard = 2;
    static constexpr uint16_t kCustodyTpm = 3;
    static constexpr uint16_t kCustodyPassphrase = 4;
    static constexpr uint16_t kCustodyRecovery = 5;
    //! Unlock, NewSecret, Ask, CardSecret and RecoveryChoice are answered with a secret (an Ask's yes to a
    //! confirmation, and a RecoveryChoice's "a new key": an empty one), the others with a yes or no.
    static bool takesSecret(uint16_t type)
    {
        return type == kUnlockPrompt || type == kNewSecretPrompt || type == kAskPrompt || type == kCardSecretPrompt
                || type == kRecoveryChoicePrompt;
    }

    struct Prompt
    {
        uint16_t type = 0; // B.Secret proto::k*Prompt
        uint32_t id = 0;
        uint16_t custody = 0; // the recipient type: 2 card, 3 TPM, 4 passphrase, 5 recovery key
        int tries = -1; // Unlock: PIN tries left, -1 unknown; CardSecret: the current PIN's or PUK's
        QString label; // Unlock: the card's label; Consent: the secret's label
        QString exe; // Consent, ConfirmEnrol: the program asking
        QString text; // ShowSecret: the recovery key
        QList<std::pair<uint16_t, QString>> items; // ConfirmEnrol, ConfirmCustody: custody and label, in order
        QList<uint8_t> changes; // ConfirmCustody: each item's kCustodyKept, kCustodyAdded or kCustodyRemoved
        bool rotate = false; // ConfirmCustody: something is removed, so a new master key
        bool again = false; // RecoveryChoice: the key typed last was not it
        // CardSecret: the operation (kCard*Pin/Puk/Generate), the value asked for (kCardPin...), the slot a key is
        // generated in, the management key's algorithm (0x03 3DES, 0x08/0x0A/0x0C AES-128/192/256). exe asks.
        uint8_t cardAction = 0;
        uint8_t cardWhat = 0;
        uint8_t slot = 0;
        uint8_t keyAlg = 0;
        // Ask. exe is the helper that asked; the requester started it and the starter started the
        // requester (empty: not identifiable, only the name it gives itself). The rest is the program's.
        uint8_t askKind = 0;
        QString requester, requesterName, starter, starterName, reported;
        QString askTitle, description, fieldPrompt, okLabel, cancelLabel;
        // SshSign: exe is ssh, starter/starterName who started it; host is empty unless B.Secret confirmed
        // it through known_hosts; askPin: B.Secret wants the card PIN too (tries above); untilLock: whether
        // "until locked" may be offered.
        QString user, host, fingerprint, keyLabel;
        bool askPin = false;
        bool untilLock = false;
        // Consent: whether "always for this program" may be offered (single sign-on, B.Secret docs/sso.md).
        bool always = false;
    };

    //! Starts \a core with \a environment reduced to what the core may see.
    SecretChannel(const QString &core, const QProcessEnvironment &environment, QObject *parent = nullptr);
    //! A channel on an already connected socket and no process, for tests.
    explicit SecretChannel(int socket, QObject *parent = nullptr);
    ~SecretChannel() override;

    void start();
    bool isLocked() const { return m_locked; }

    //! Answers an Unlock, NewSecret, Ask, CardSecret or RecoveryChoice prompt; no \a secret = cancelled (an Ask: also
    //! "no"). An Ask's yes to a confirmation, and a RecoveryChoice's "a new key", is an empty secret. The
    //! secret is wiped after use.
    void answerSecret(const Prompt &prompt, std::optional<QByteArray> secret);
    //! Answers a Consent, ConfirmEnrol, ShowSecret, ConfirmSso, ManagerAccess or ConfirmCustody prompt: 0 no, 1 yes
    //! (once), 2 yes until lock, 3 (a Consent that offered it) always for this program.
    void answerConsent(const Prompt &prompt, uint8_t consent);
    /*!
     * The core's question "did B.QS start the process with this pidfd inode from a system entry" (single
     * sign-on) is answered at once with \a lookup's program (empty: no), without a prompt.
     */
    void setLaunchLookup(std::function<QString(quint64)> lookup) { m_launchLookup = std::move(lookup); }
    //! Answers an SshSign prompt: the consent as above and, when the prompt asked for it, the PIN (wiped
    //! after use). No PIN with a no.
    void answerSsh(const Prompt &prompt, uint8_t consent, std::optional<QByteArray> pin);

    //! The core's environment: what B.Secret's core accepts from B.QS, nothing else (no LD_*).
    static QProcessEnvironment coreEnvironment(const QProcessEnvironment &session);

Q_SIGNALS:
    void promptReceived(const bqs::shell::SecretChannel::Prompt &prompt);
    //! The core went away with a prompt open: hide it, its answer has nowhere to go.
    void promptWithdrawn();
    void lockedChanged(bool locked);

private:
    void attach(int socket);
    void detach();
    void readPrompt();
    void send(const uint8_t *data, size_t size);

    HelperSupervisor *m_core = nullptr;
    int m_socket = -1;
    QSocketNotifier *m_notifier = nullptr;
    std::optional<uint32_t> m_open; // the id of the prompt awaiting an answer
    bool m_locked = true;
    std::function<QString(quint64)> m_launchLookup;
};

} // namespace bqs::shell
