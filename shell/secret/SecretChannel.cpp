#include "shell/secret/SecretChannel.hpp"

#include "shell/HelperSupervisor.hpp"

#include "proto/Prompt.hpp" // BSecret::Prompt

#include <QDebug>
#include <QSocketNotifier>

#include <cerrno>
#include <fcntl.h>
#include <string_view>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace bqs::shell {

namespace {

namespace proto = bsecret::proto;

static_assert(SecretChannel::kUnlockPrompt == proto::kUnlockPrompt
              && SecretChannel::kConsentPrompt == proto::kConsentPrompt
              && SecretChannel::kConfirmEnrolPrompt == proto::kConfirmEnrolPrompt
              && SecretChannel::kNewSecretPrompt == proto::kNewSecretPrompt
              && SecretChannel::kShowSecretPrompt == proto::kShowSecretPrompt
              && SecretChannel::kAskPrompt == proto::kAskPrompt
              && SecretChannel::kSshSignPrompt == proto::kSshSignPrompt
              && SecretChannel::kConfirmSsoPrompt == proto::kConfirmSsoPrompt
              && SecretChannel::kManagerAccessPrompt == proto::kManagerAccessPrompt
              && SecretChannel::kCardSecretPrompt == proto::kCardSecretPrompt
              && SecretChannel::kConfirmCustodyPrompt == proto::kConfirmCustodyPrompt
              && SecretChannel::kRecoveryChoicePrompt == proto::kRecoveryChoicePrompt
              && SecretChannel::kCustodyKept == uint8_t(proto::CustodyChange::Kept)
              && SecretChannel::kCustodyAdded == uint8_t(proto::CustodyChange::Added)
              && SecretChannel::kCustodyRemoved == uint8_t(proto::CustodyChange::Removed)
              && SecretChannel::kConsentAlways == uint8_t(proto::Consent::AllowAlways));
static_assert(SecretChannel::kCardChangePin == uint8_t(proto::CardAction::ChangePin)
              && SecretChannel::kCardChangePuk == uint8_t(proto::CardAction::ChangePuk)
              && SecretChannel::kCardUnblockPin == uint8_t(proto::CardAction::UnblockPin)
              && SecretChannel::kCardGenerate == uint8_t(proto::CardAction::Generate)
              && SecretChannel::kCardPin == uint8_t(proto::CardSecret::Pin)
              && SecretChannel::kCardNewPin == uint8_t(proto::CardSecret::NewPin)
              && SecretChannel::kCardPuk == uint8_t(proto::CardSecret::Puk)
              && SecretChannel::kCardNewPuk == uint8_t(proto::CardSecret::NewPuk)
              && SecretChannel::kCardManagementKey == uint8_t(proto::CardSecret::ManagementKey));
static_assert(SecretChannel::kAskSecret == uint8_t(proto::AskKind::Secret)
              && SecretChannel::kAskNewSecret == uint8_t(proto::AskKind::NewSecret)
              && SecretChannel::kAskText == uint8_t(proto::AskKind::Text)
              && SecretChannel::kAskConfirm == uint8_t(proto::AskKind::Confirm)
              && SecretChannel::kAskMessage == uint8_t(proto::AskKind::Message)
              && SecretChannel::kMaxAskAnswer == qsizetype(proto::kMaxAskAnswer));

QString fromView(std::string_view text)
{
    return QString::fromUtf8(text.data(), qsizetype(text.size()));
}

template <typename T>
void wipe(T &bytes)
{
    // volatile: the compiler may not drop stores to memory about to be freed.
    volatile char *p = reinterpret_cast<volatile char *>(bytes.data());
    for (qsizetype i = 0; i < qsizetype(bytes.size()); ++i)
        p[i] = 0;
}

} // namespace

SecretChannel::SecretChannel(const QString &core, const QProcessEnvironment &environment, QObject *parent)
    : QObject(parent)
{
    // 0: B.QS closed the channel; 1: the vault is held by another core or cannot be opened; 2: no
    // fd 3. None of them changes by starting the core again.
    HelperSupervisor::Policy policy;
    policy.finalExitCodes = { 0, 1, 2 };
    m_core = new HelperSupervisor(core, {}, coreEnvironment(environment), policy, this);
    m_core->setPrepare([this](QProcess &process) {
        detach();
        int pair[2];
        if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0) {
            qWarning() << "B.QS cannot create the B.Secret prompt channel:" << strerror(errno);
            return false;
        }
        const int child = pair[1];
        // In the child, before exec: its end becomes fd 3 (dup2 clears close-on-exec). The Unix
        // parameters run after this and close every descriptor from 4 up, so the core inherits
        // nothing else of B.QS.
        process.setChildProcessModifier([child] {
            if (child == 3)
                fcntl(3, F_SETFD, 0);
            else
                dup2(child, 3);
        });
        QProcess::UnixProcessParameters parameters;
        parameters.flags =
                QProcess::UnixProcessFlag::CloseFileDescriptors | QProcess::UnixProcessFlag::ResetSignalHandlers;
        parameters.lowestFileDescriptorToClose = 4;
        process.setUnixProcessParameters(parameters);
        connect(&process, &QProcess::started, this, [child] { ::close(child); }, Qt::SingleShotConnection);
        connect(&process, &QProcess::errorOccurred, this, [child] { ::close(child); }, Qt::SingleShotConnection);
        attach(pair[0]);
        return true;
    });
    connect(m_core, &HelperSupervisor::exited, this, &SecretChannel::detach);
}

SecretChannel::SecretChannel(int socket, QObject *parent) : QObject(parent)
{
    attach(socket);
}

SecretChannel::~SecretChannel()
{
    detach(); // the core sees its channel close and ends; the supervisor stops whatever is left
}

void SecretChannel::start()
{
    if (m_core)
        m_core->start();
}

QProcessEnvironment SecretChannel::coreEnvironment(const QProcessEnvironment &session)
{
    static const QStringList kKeep = {
        QStringLiteral("HOME"),           QStringLiteral("XDG_RUNTIME_DIR"),          QStringLiteral("XDG_DATA_HOME"),
        QStringLiteral("XDG_STATE_HOME"), QStringLiteral("DBUS_SESSION_BUS_ADDRESS"), QStringLiteral("LANG"),
        QStringLiteral("BSECRET_SSH_AGENT") // the session's SSH agent setting, passed on to the broker
    };
    QProcessEnvironment core;
    for (const QString &name : session.keys()) {
        if (kKeep.contains(name) || name.startsWith(QLatin1String("LC_")))
            core.insert(name, session.value(name));
    }
    return core;
}

void SecretChannel::attach(int socket)
{
    m_socket = socket;
    m_notifier = new QSocketNotifier(socket, QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, &SecretChannel::readPrompt);
}

void SecretChannel::detach()
{
    if (m_socket < 0)
        return;
    delete m_notifier;
    m_notifier = nullptr;
    ::close(m_socket);
    m_socket = -1;
    if (std::exchange(m_open, std::nullopt))
        emit promptWithdrawn();
    if (!std::exchange(m_locked, true))
        emit lockedChanged(true);
}

void SecretChannel::readPrompt()
{
    std::vector<uint8_t> buffer(proto::kMaxMessage);
    iovec iov{ buffer.data(), buffer.size() };
    msghdr message{};
    message.msg_iov = &iov;
    message.msg_iovlen = 1;
    const ssize_t n = recvmsg(m_socket, &message, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
    if (n < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    if (n <= 0) {
        detach(); // the core is gone; its supervisor decides about a restart
        return;
    }
    const auto decoded = (message.msg_flags & MSG_TRUNC)
            ? bsecret::Result<proto::DecodedPrompt>(std::unexpected(bsecret::Error{ bsecret::Errc::TooLarge }))
            : proto::decodePrompt(bsecret::ByteView(buffer.data(), size_t(n)));
    if (!decoded) {
        qWarning() << "B.QS: malformed message from bsecret-core, error" << int(decoded.error().code);
        return;
    }
    if (const auto *note = std::get_if<proto::StateNote>(&decoded->prompt)) {
        if (std::exchange(m_locked, note->locked) != note->locked)
            emit lockedChanged(note->locked);
        return;
    }
    if (const auto *query = std::get_if<proto::LaunchQuery>(&decoded->prompt)) {
        // Nothing to draw: B.QS's own record of what it started (single sign-on).
        const QByteArray program = m_launchLookup ? m_launchLookup(query->inode).toUtf8() : QByteArray();
        std::vector<uint8_t> out(proto::kMaxMessage);
        auto encoded = proto::encodeAnswer(out, proto::kLaunchQuery, decoded->header.id,
                                           proto::LaunchAnswer{ std::string_view(program.constData(), size_t(program.size())) });
        if (!encoded) // a path over the protocol's limit: not one of ours
            encoded = proto::encodeAnswer(out, proto::kLaunchQuery, decoded->header.id, proto::LaunchAnswer{});
        if (encoded && m_socket >= 0 && ::send(m_socket, encoded->data(), encoded->size(), MSG_NOSIGNAL | MSG_DONTWAIT) != ssize_t(encoded->size()))
            qWarning() << "B.QS cannot answer bsecret-core:" << strerror(errno);
        return;
    }

    Prompt prompt;
    prompt.type = decoded->header.type;
    prompt.id = decoded->header.id;
    std::visit(
            [&](const auto &p) {
                using T = std::decay_t<decltype(p)>;
                if constexpr (std::is_same_v<T, proto::UnlockPrompt>) {
                    prompt.custody = p.custody;
                    prompt.tries = p.tries;
                    prompt.label = fromView(p.label);
                } else if constexpr (std::is_same_v<T, proto::ConsentPrompt>) {
                    prompt.exe = fromView(p.exe);
                    prompt.label = fromView(p.label);
                    prompt.always = p.always;
                } else if constexpr (std::is_same_v<T, proto::ConfirmSsoPrompt>
                                     || std::is_same_v<T, proto::ManagerAccessPrompt>) {
                    prompt.exe = fromView(p.exe);
                } else if constexpr (std::is_same_v<T, proto::ConfirmEnrolPrompt>) {
                    prompt.exe = fromView(p.exe);
                    for (const proto::EnrolItem &item : p.items)
                        prompt.items.append({ item.custody, fromView(item.label) });
                } else if constexpr (std::is_same_v<T, proto::ConfirmCustodyPrompt>) {
                    prompt.exe = fromView(p.exe);
                    prompt.rotate = p.rotate;
                    for (const proto::CustodyLine &line : p.lines) {
                        prompt.items.append({ line.custody, fromView(line.label) });
                        prompt.changes.append(uint8_t(line.change));
                    }
                } else if constexpr (std::is_same_v<T, proto::RecoveryChoicePrompt>) {
                    prompt.again = p.again;
                } else if constexpr (std::is_same_v<T, proto::CardSecretPrompt>) {
                    prompt.exe = fromView(p.exe);
                    prompt.cardAction = uint8_t(p.action);
                    prompt.cardWhat = uint8_t(p.what);
                    prompt.tries = p.tries;
                    prompt.slot = p.slot;
                    prompt.keyAlg = p.alg;
                } else if constexpr (std::is_same_v<T, proto::NewSecretPrompt>) {
                    prompt.custody = p.custody;
                } else if constexpr (std::is_same_v<T, proto::ShowSecretPrompt>) {
                    prompt.custody = p.custody;
                    prompt.text = fromView(p.text);
                } else if constexpr (std::is_same_v<T, proto::AskPrompt>) {
                    prompt.exe = fromView(p.exe);
                    prompt.requester = fromView(p.requester);
                    prompt.requesterName = fromView(p.requesterName);
                    prompt.starter = fromView(p.starter);
                    prompt.starterName = fromView(p.starterName);
                    prompt.reported = fromView(p.reported);
                    prompt.askKind = uint8_t(p.kind);
                    prompt.askTitle = fromView(p.title);
                    prompt.description = fromView(p.description);
                    prompt.fieldPrompt = fromView(p.prompt);
                    prompt.okLabel = fromView(p.ok);
                    prompt.cancelLabel = fromView(p.cancel);
                } else if constexpr (std::is_same_v<T, proto::SshSignPrompt>) {
                    prompt.exe = fromView(p.exe);
                    prompt.starter = fromView(p.starter);
                    prompt.starterName = fromView(p.starterName);
                    prompt.user = fromView(p.user);
                    prompt.host = fromView(p.host);
                    prompt.fingerprint = fromView(p.fingerprint);
                    prompt.keyLabel = fromView(p.key);
                    prompt.askPin = p.askPin;
                    prompt.tries = p.tries;
                    prompt.untilLock = p.untilLock;
                }
            },
            decoded->prompt);
    wipe(buffer); // a ShowSecret carried the recovery key
    m_open = prompt.id;
    emit promptReceived(prompt);
}

void SecretChannel::answerSecret(const Prompt &prompt, std::optional<QByteArray> secret)
{
    if (m_open != prompt.id || !proto::takesSecret(prompt.type)) {
        if (secret)
            wipe(*secret);
        return;
    }
    std::vector<uint8_t> buffer(proto::kMaxMessage);
    proto::UnlockAnswer answer;
    const bool ask = prompt.type == kAskPrompt;
    const bool mayBeEmpty = ask || prompt.type == kRecoveryChoicePrompt; // a confirmation; "a new key"
    if (secret && (mayBeEmpty || !secret->isEmpty())
        && size_t(secret->size()) <= (ask ? proto::kMaxAskAnswer : proto::kMaxPin)) {
        answer.cancelled = false;
        answer.pin = bsecret::ByteView(reinterpret_cast<const uint8_t *>(secret->constData()), size_t(secret->size()));
    }
    if (const auto encoded = proto::encodeAnswer(buffer, prompt.type, prompt.id, answer))
        send(encoded->data(), encoded->size());
    if (secret)
        wipe(*secret);
    wipe(buffer);
}

void SecretChannel::answerConsent(const Prompt &prompt, uint8_t consent)
{
    if (m_open != prompt.id || proto::takesSecret(prompt.type) || prompt.type == kSshSignPrompt)
        return;
    if (consent == kConsentAlways && !(prompt.type == kConsentPrompt && prompt.always))
        consent = 0; // never a choice the prompt did not offer
    std::vector<uint8_t> buffer(proto::kMaxMessage);
    if (const auto encoded = proto::encodeAnswer(buffer, prompt.type, prompt.id, proto::Consent(consent)))
        send(encoded->data(), encoded->size());
}

void SecretChannel::answerSsh(const Prompt &prompt, uint8_t consent, std::optional<QByteArray> pin)
{
    if (m_open != prompt.id || prompt.type != kSshSignPrompt) {
        if (pin)
            wipe(*pin);
        return;
    }
    std::vector<uint8_t> buffer(proto::kMaxMessage);
    proto::SshAnswer answer; // Deny unless it is a yes this protocol knows
    if (consent == uint8_t(proto::Consent::AllowOnce) || consent == uint8_t(proto::Consent::AllowUntilLock)) {
        answer.consent = proto::Consent(consent);
        if (pin && size_t(pin->size()) <= proto::kMaxPin)
            answer.pin = bsecret::ByteView(reinterpret_cast<const uint8_t *>(pin->constData()), size_t(pin->size()));
    }
    if (const auto encoded = proto::encodeAnswer(buffer, prompt.type, prompt.id, answer))
        send(encoded->data(), encoded->size());
    if (pin)
        wipe(*pin);
    wipe(buffer);
}

void SecretChannel::send(const uint8_t *data, size_t size)
{
    m_open.reset();
    if (m_socket >= 0 && ::send(m_socket, data, size, MSG_NOSIGNAL | MSG_DONTWAIT) != ssize_t(size))
        qWarning() << "B.QS cannot answer bsecret-core:" << strerror(errno);
}

} // namespace bqs::shell
