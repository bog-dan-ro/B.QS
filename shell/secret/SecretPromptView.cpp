#include "shell/secret/SecretPromptView.hpp"

#include "decorations/BeLook.hpp"

#include <QBoxLayout>
#include <QCoreApplication>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>

#include <algorithm>

namespace bqs::shell {

namespace {

constexpr int kWidth = 420;
constexpr qsizetype kMaxSecret = 64; // B.Secret's prompt answers carry at most 64 bytes
constexpr qsizetype kMaxTpmPin = 32; // a TPM authValue is at most a SHA-256 digest
constexpr int kMinCardPin = 6; // a PIV PIN
constexpr int kMaxCardPin = 8;

QString custodyName(uint16_t custody, const QString &label)
{
    switch (custody) {
    case SecretChannel::kCustodyCard:
        return label.isEmpty() ? SecretPromptView::tr("a smart card")
                               : SecretPromptView::tr("the smart card “%1”").arg(label);
    case SecretChannel::kCustodyTpm:
        return SecretPromptView::tr("this computer's TPM and a PIN");
    case SecretChannel::kCustodyPassphrase:
        return SecretPromptView::tr("a passphrase");
    case SecretChannel::kCustodyRecovery:
        return SecretPromptView::tr("a recovery key");
    default:
        return SecretPromptView::tr("an unknown custody (%1)").arg(custody);
    }
}

// The management key's length in hexadecimal digits and its cipher, by its PIV algorithm; 0 for one B.QS does not know.
int keyDigits(uint8_t alg)
{
    switch (alg) {
    case 0x03:
    case 0x0A:
        return 48;
    case 0x08:
        return 32;
    case 0x0C:
        return 64;
    default:
        return 0;
    }
}

QString keyCipher(uint8_t alg)
{
    switch (alg) {
    case 0x03:
        return QStringLiteral("3DES");
    case 0x08:
        return QStringLiteral("AES-128");
    case 0x0A:
        return QStringLiteral("AES-192");
    case 0x0C:
        return QStringLiteral("AES-256");
    default:
        return SecretPromptView::tr("algorithm %1").arg(alg);
    }
}

bool isNewCardValue(const SecretChannel::Prompt &p)
{
    return p.type == SecretChannel::kCardSecretPrompt
            && (p.cardWhat == SecretChannel::kCardNewPin || p.cardWhat == SecretChannel::kCardNewPuk);
}

// A card operation's prompt: what it is for, then the value asked.
QString cardMessage(const SecretChannel::Prompt &p)
{
    const QString slot = QStringLiteral("%1").arg(p.slot, 2, 16, QLatin1Char('0')).toUpper();
    QString text;
    switch (p.cardAction) {
    case SecretChannel::kCardChangePin:
        text = SecretPromptView::tr("%1 asks to change your smart card's PIN.").arg(p.exe);
        break;
    case SecretChannel::kCardChangePuk:
        text = SecretPromptView::tr("%1 asks to change your smart card's PUK.").arg(p.exe);
        break;
    case SecretChannel::kCardUnblockPin:
        text = SecretPromptView::tr("%1 asks to unblock your smart card's PIN with its PUK.").arg(p.exe);
        break;
    case SecretChannel::kCardGenerate:
        text = SecretPromptView::tr("%1 asks to generate a new P-384 key in your smart card's slot %2. The slot is "
                                    "empty; nothing else on the card changes.")
                       .arg(p.exe, slot);
        break;
    default:
        text = SecretPromptView::tr("%1 asks for a value of your smart card.").arg(p.exe);
        break;
    }
    text += QLatin1Char(' ');
    switch (p.cardWhat) {
    case SecretChannel::kCardPin:
        text += SecretPromptView::tr("Type its current PIN.");
        if (p.tries == 1)
            text += QLatin1Char(' ') + SecretPromptView::tr("One try is left before the card locks.");
        else if (p.tries > 1)
            text += QLatin1Char(' ') + SecretPromptView::tr("%1 tries left.").arg(p.tries);
        break;
    case SecretChannel::kCardPuk:
        text += SecretPromptView::tr("Type its PUK.");
        if (p.tries == 1)
            text += QLatin1Char(' ')
                    + SecretPromptView::tr("One try is left: after a wrong one the card's keys can only be erased.");
        else if (p.tries > 1)
            text += QLatin1Char(' ') + SecretPromptView::tr("%1 tries left.").arg(p.tries);
        break;
    case SecretChannel::kCardNewPin:
        text += SecretPromptView::tr("Choose the new PIN: 6 to 8 digits.");
        break;
    case SecretChannel::kCardNewPuk:
        text += SecretPromptView::tr("Choose the new PUK: 6 to 8 digits.");
        break;
    case SecretChannel::kCardManagementKey:
        text += keyDigits(p.keyAlg)
                ? SecretPromptView::tr("Type the card's management key: %1 hexadecimal digits (%2).")
                          .arg(keyDigits(p.keyAlg))
                          .arg(keyCipher(p.keyAlg))
                : SecretPromptView::tr("Type the card's management key in hexadecimal digits.");
        break;
    }
    return text;
}

// What is wrong with a card value as typed, or nothing: a current PIN or PUK 6 to 8 characters, a new one 6 to 8
// digits (what PIV cards take), the management key as many hexadecimal digits as its cipher's key has.
QString cardValueError(const SecretChannel::Prompt &p, const QString &value)
{
    const QByteArray bytes = value.toUtf8();
    switch (p.cardWhat) {
    case SecretChannel::kCardPin:
    case SecretChannel::kCardPuk:
        if (bytes.size() < kMinCardPin || bytes.size() > kMaxCardPin)
            return SecretPromptView::tr("It has %1 to %2 characters.").arg(kMinCardPin).arg(kMaxCardPin);
        return {};
    case SecretChannel::kCardNewPin:
    case SecretChannel::kCardNewPuk:
        if (bytes.size() < kMinCardPin || bytes.size() > kMaxCardPin
            || !std::ranges::all_of(bytes, [](char c) { return c >= '0' && c <= '9'; }))
            return SecretPromptView::tr("Use %1 to %2 digits.").arg(kMinCardPin).arg(kMaxCardPin);
        return {};
    case SecretChannel::kCardManagementKey: {
        const int digits = keyDigits(p.keyAlg);
        const bool hex = std::ranges::all_of(bytes, [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        });
        if (!hex || (digits ? bytes.size() != digits : bytes.size() % 2 != 0))
            return digits ? SecretPromptView::tr("Type %1 hexadecimal digits (0-9, A-F).").arg(digits)
                          : SecretPromptView::tr("Type hexadecimal digits (0-9, A-F).");
        return {};
    }
    default:
        return {};
    }
}

QString unlockMessage(const SecretChannel::Prompt &p)
{
    switch (p.custody) {
    case SecretChannel::kCustodyCard: {
        QString text = p.label.isEmpty()
                ? SecretPromptView::tr("Insert your smart card and type its PIN.")
                : SecretPromptView::tr("Insert the smart card “%1” and type its PIN.").arg(p.label);
        if (p.tries == 1)
            text += QLatin1Char(' ') + SecretPromptView::tr("One try is left before the card locks.");
        else if (p.tries > 1)
            text += QLatin1Char(' ') + SecretPromptView::tr("%1 tries left.").arg(p.tries);
        return text;
    }
    case SecretChannel::kCustodyTpm:
        return SecretPromptView::tr("Type the PIN of your secrets on this computer's TPM.");
    case SecretChannel::kCustodyPassphrase:
        return SecretPromptView::tr("Type your B.Secret passphrase.");
    case SecretChannel::kCustodyRecovery:
        return SecretPromptView::tr("Type your recovery key.");
    default:
        return SecretPromptView::tr("Type the secret that opens your vault.");
    }
}

} // namespace

SecretPromptView::SecretPromptView(QWidget *parent) : ShellWidget(parent)
{
    setObjectName(QStringLiteral("secretPromptView"));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(8);

    m_title = new QLabel(this);
    QFont bold = m_title->font();
    bold.setBold(true);
    m_title->setFont(bold);
    m_from = new QLabel(this);
    m_from->setWordWrap(true);
    m_message = new QLabel(this);
    m_message->setWordWrap(true);
    m_secretText = new QLabel(this);
    QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    fixed.setPointSizeF(fixed.pointSizeF() * 1.4);
    m_secretText->setFont(fixed);
    m_secretText->setAlignment(Qt::AlignCenter);
    m_first = new QLineEdit(this);
    m_second = new QLineEdit(this);
    for (QLineEdit *field : { m_first, m_second }) {
        field->setEchoMode(QLineEdit::Password);
        field->setMaxLength(int(kMaxSecret));
        field->installEventFilter(this);
    }
    m_error = new QLabel(this);
    m_error->setFont(bold);
    m_error->setWordWrap(true);
    // Labels, executable paths and every Ask text come from programs: never rich text.
    for (QLabel *label : { m_title, m_from, m_message, m_secretText, m_error })
        label->setTextFormat(Qt::PlainText);

    layout->addWidget(m_title);
    layout->addWidget(m_from);
    layout->addWidget(m_message);
    layout->addWidget(m_secretText);
    layout->addWidget(m_first);
    layout->addWidget(m_second);
    layout->addWidget(m_error);
    m_buttonRow = new QHBoxLayout;
    m_buttonRow->setSpacing(8);
    layout->addLayout(m_buttonRow);
}

QSize SecretPromptView::sizeHint() const
{
    return QSize(kWidth, layout()->totalHeightForWidth(kWidth));
}

void SecretPromptView::showPrompt(const SecretChannel::Prompt &prompt)
{
    m_prompt = prompt;
    qDeleteAll(m_buttons);
    m_buttons.clear();
    while (QLayoutItem *item = m_buttonRow->takeAt(0))
        delete item;
    m_buttonRow->addStretch();
    m_focusChain.clear();
    clearFields();
    m_error->hide();
    m_secretText->hide();
    m_from->hide();
    m_message->setIndent(-1);
    m_first->hide();
    m_second->hide();
    for (QLineEdit *field : { m_first, m_second }) {
        field->setEchoMode(QLineEdit::Password);
        field->setMaxLength(int(kMaxSecret));
    }

    switch (prompt.type) {
    case SecretChannel::kUnlockPrompt:
        m_title->setText(tr("Unlock your secrets"));
        m_message->setText(unlockMessage(prompt));
        m_first->setPlaceholderText(prompt.custody == SecretChannel::kCustodyCard ? tr("PIN") : QString());
        m_first->show();
        m_focusChain = { m_first };
        addButton(tr("Cancel"), [this] { cancel(); });
        addButton(tr("Unlock"), [this] { submit(); });
        break;
    case SecretChannel::kNewSecretPrompt: {
        const bool tpm = prompt.custody == SecretChannel::kCustodyTpm;
        m_title->setText(tpm ? tr("Choose a TPM PIN") : tr("Choose a passphrase"));
        m_message->setText(tpm ? tr("This PIN and this computer's TPM will open your secrets. "
                                    "Up to %1 characters.")
                                           .arg(kMaxTpmPin)
                               : tr("This passphrase opens your secrets without the card. Make it long: "
                                    "it is checked slowly on purpose."));
        m_first->setPlaceholderText(tr("New"));
        m_second->setPlaceholderText(tr("Again"));
        m_first->show();
        m_second->show();
        m_focusChain = { m_first, m_second };
        addButton(tr("Cancel"), [this] { cancel(); });
        addButton(tr("OK"), [this] { submit(); });
        break;
    }
    case SecretChannel::kConsentPrompt:
        m_title->setText(tr("Release a secret"));
        m_message->setText(tr("%1 asks for the secret “%2”.").arg(prompt.exe, prompt.label));
        addButton(tr("Deny"), [this] { emit answeredConsent(0); });
        addButton(tr("Allow once"), [this] { emit answeredConsent(1); });
        addButton(tr("Allow until locked"), [this] { emit answeredConsent(2); });
        // Single sign-on is on and B.QS started this very program from the applications menu, untampered.
        if (prompt.always)
            addButton(tr("Always for this program"), [this] { emit answeredConsent(SecretChannel::kConsentAlways); });
        break;
    case SecretChannel::kConfirmSsoPrompt:
        m_title->setText(tr("Turn on single sign-on"));
        m_message->setText(tr("%1 asks to turn on single sign-on. A program you then allow “always” gets "
                              "that secret without asking, while your secrets are unlocked — if B.QS started "
                              "it from the applications menu and nothing traces it or loaded code into it "
                              "from a place you can write. Turn it off with “bsecret sso off”.")
                                   .arg(prompt.exe));
        addButton(tr("Cancel"), [this] { emit answeredConsent(0); });
        addButton(tr("Turn on"), [this] { emit answeredConsent(1); });
        break;
    case SecretChannel::kManagerAccessPrompt:
        m_title->setText(tr("Open the secrets manager"));
        m_message->setText(tr("%1 asks to see and change every program's secrets, their values included, until "
                              "your secrets are locked again.")
                                   .arg(prompt.exe));
        addButton(tr("Deny"), [this] { emit answeredConsent(0); });
        addButton(tr("Allow"), [this] { emit answeredConsent(1); });
        break;
    case SecretChannel::kConfirmCustodyPrompt: {
        QString text =
                tr("%1 asks to change what opens your secrets. They will open with, in this order:").arg(prompt.exe);
        QStringList removed;
        for (qsizetype i = 0; i < prompt.items.size(); ++i) {
            const auto &[custody, label] = prompt.items.at(i);
            const uint8_t change = prompt.changes.value(i);
            if (change == SecretChannel::kCustodyRemoved)
                removed.append(custodyName(custody, label));
            else
                text += QStringLiteral("\n• ") + custodyName(custody, label)
                        + (change == SecretChannel::kCustodyAdded ? QLatin1Char(' ') + tr("(new)") : QString());
        }
        if (!removed.isEmpty())
            text += QStringLiteral("\n") + tr("No longer: %1.").arg(removed.join(QStringLiteral(", ")));
        if (prompt.rotate) {
            // Through a new master key every custody but a card is made again (B.Secret's Custody.cpp).
            bool hadRecovery = false;
            for (qsizetype i = 0; i < prompt.items.size(); ++i)
                hadRecovery |= prompt.items.at(i).first == SecretChannel::kCustodyRecovery
                        && prompt.changes.value(i) != SecretChannel::kCustodyAdded;
            QStringList next;
            for (qsizetype i = 0; i < prompt.items.size(); ++i) {
                if (prompt.changes.value(i) == SecretChannel::kCustodyRemoved)
                    continue;
                const uint16_t custody = prompt.items.at(i).first;
                if (custody == SecretChannel::kCustodyTpm)
                    next.append(tr("a TPM PIN"));
                else if (custody == SecretChannel::kCustodyPassphrase)
                    next.append(tr("a passphrase"));
                else if (custody == SecretChannel::kCustodyRecovery)
                    next.append(hadRecovery ? tr("your recovery key, typed again, or a new one")
                                            : tr("a new recovery key"));
            }
            text += QStringLiteral("\n\n") + tr("Because something is removed, B.Secret makes a new master key.");
            if (!next.isEmpty())
                text += QLatin1Char(' ') + tr("It then asks for %1.").arg(next.join(QStringLiteral("; ")));
            text += QLatin1Char(' ') + tr("A copy of the old vault still opens with what opened it before.");
        }
        m_title->setText(tr("Change what opens your secrets"));
        m_message->setText(text);
        addButton(tr("Cancel"), [this] { emit answeredConsent(0); });
        addButton(tr("Change"), [this] { emit answeredConsent(1); });
        break;
    }
    case SecretChannel::kCardSecretPrompt: {
        const bool twice = isNewCardValue(prompt);
        const bool key = prompt.cardWhat == SecretChannel::kCardManagementKey;
        switch (prompt.cardAction) {
        case SecretChannel::kCardChangePin:
            m_title->setText(tr("Change your card's PIN"));
            break;
        case SecretChannel::kCardChangePuk:
            m_title->setText(tr("Change your card's PUK"));
            break;
        case SecretChannel::kCardUnblockPin:
            m_title->setText(tr("Unblock your card's PIN"));
            break;
        default:
            m_title->setText(tr("Generate a key on your card"));
            break;
        }
        m_message->setText(cardMessage(prompt));
        m_first->setPlaceholderText(key                                                  ? tr("Management key")
                                            : twice                                      ? tr("New")
                                            : prompt.cardWhat == SecretChannel::kCardPuk ? tr("PUK")
                                                                                         : tr("PIN"));
        m_first->setMaxLength(key ? int(kMaxSecret) : kMaxCardPin);
        m_first->show();
        m_focusChain = { m_first };
        if (twice) {
            m_second->setPlaceholderText(tr("Again"));
            m_second->setMaxLength(kMaxCardPin);
            m_second->show();
            m_focusChain.append(m_second);
        }
        addButton(tr("Cancel"), [this] { cancel(); });
        // The current PIN or PUK comes first and the new one in the next prompt, which carries the verb.
        const QString verb = key ? tr("Generate")
                : twice          ? (prompt.cardAction == SecretChannel::kCardUnblockPin ? tr("Unblock") : tr("Change"))
                                 : tr("Next");
        addButton(verb, [this] { submit(); });
        break;
    }
    case SecretChannel::kRecoveryChoicePrompt:
        m_title->setText(tr("Keep your recovery key?"));
        m_message->setText(tr("B.Secret makes a new master key for your secrets. Type your recovery key to keep it, "
                              "or get a new one, shown once for you to write down."));
        if (prompt.again) {
            m_error->setText(tr("That is not your recovery key."));
            m_error->show();
        }
        m_first->setPlaceholderText(tr("Recovery key"));
        m_first->show();
        m_focusChain = { m_first };
        addButton(tr("Cancel"), [this] { cancel(); });
        addButton(tr("New key"), [this] {
            clearFields();
            emit answeredSecret(QByteArray()); // empty: a new key
        });
        addButton(tr("Keep this key"), [this] { submit(); });
        break;
    case SecretChannel::kConfirmEnrolPrompt: {
        QString text = tr("%1 asks to create your B.Secret vault. It will open with:").arg(prompt.exe);
        for (const auto &[custody, label] : prompt.items)
            text += QStringLiteral("\n• ") + custodyName(custody, label);
        m_title->setText(tr("Create your secrets vault"));
        m_message->setText(text);
        addButton(tr("Cancel"), [this] { emit answeredConsent(0); });
        addButton(tr("Create"), [this] { emit answeredConsent(1); });
        break;
    }
    case SecretChannel::kAskPrompt:
        showAsk(prompt);
        break;
    case SecretChannel::kSshSignPrompt:
        showSshSign(prompt);
        break;
    case SecretChannel::kShowSecretPrompt:
        m_title->setText(tr("Your recovery key"));
        m_message->setText(tr("Write this key down and keep it away from this computer. It opens your secrets "
                              "without the card. It is shown only this once."));
        m_secretText->setText(prompt.text);
        m_secretText->show();
        addButton(tr("Cancel"), [this] { emit answeredConsent(0); });
        addButton(tr("I have written it down"), [this] { emit answeredConsent(1); });
        break;
    default:
        m_title->setText(tr("B.Secret"));
        m_message->setText(tr("An unknown request (%1).").arg(prompt.type, 0, 16));
        addButton(tr("Cancel"), [this] { cancel(); });
        break;
    }
    m_focusChain += QList<QWidget *>(m_buttons.cbegin(), m_buttons.cend());
    // Fields first; otherwise the "no" button, so Enter alone never says yes.
    focusAt(0);
    if (prompt.type == SecretChannel::kAskPrompt)
        m_message->setIndent(12); // room for the quotation bar
    resize(sizeHint());
    m_shownAt.start();
    invalidate();
    emit sizeChanged();
}

namespace {

// A requester or a starter as the prompt names it: its executable, or the name it gives itself.
QString who(const QString &exe, const QString &name)
{
    if (!exe.isEmpty())
        return exe;
    return name.isEmpty() ? SecretPromptView::tr("a program that cannot be identified")
                          : SecretPromptView::tr("a program that cannot be identified (it calls itself “%1”)").arg(name);
}

} // namespace

void SecretPromptView::showAsk(const SecretChannel::Prompt &prompt)
{
    m_title->setText(tr("A program asks"));
    QString from;
    const QString requester = who(prompt.requester, prompt.requesterName);
    if (prompt.starter.isEmpty() && prompt.starterName.isEmpty())
        from = tr("%1 asks:").arg(requester);
    else
        from = tr("%1, started by %2, asks:").arg(requester, who(prompt.starter, prompt.starterName));
    if (!prompt.reported.isEmpty())
        from += QLatin1Char('\n') + tr("It says it asks for %1.").arg(prompt.reported);
    from += QLatin1Char('\n') + tr("(through %1)").arg(prompt.exe);
    if (!from.isEmpty())
        from[0] = from[0].toUpper(); // "A program that cannot be identified ..." opens the sentence
    m_from->setText(from);
    m_from->show();

    QString text = prompt.askTitle;
    if (!prompt.description.isEmpty())
        text += (text.isEmpty() ? QString() : QStringLiteral("\n")) + prompt.description;
    m_message->setText(text);

    const QString ok = prompt.okLabel.isEmpty() ? tr("OK") : prompt.okLabel;
    const QString no = prompt.cancelLabel.isEmpty() ? tr("Cancel") : prompt.cancelLabel;
    for (QLineEdit *field : { m_first, m_second })
        field->setMaxLength(int(SecretChannel::kMaxAskAnswer));
    switch (prompt.askKind) {
    case SecretChannel::kAskNewSecret:
        m_second->setPlaceholderText(tr("Again"));
        m_second->show();
        [[fallthrough]];
    case SecretChannel::kAskSecret:
    case SecretChannel::kAskText:
        if (prompt.askKind == SecretChannel::kAskText)
            m_first->setEchoMode(QLineEdit::Normal);
        m_first->setPlaceholderText(prompt.fieldPrompt);
        m_first->show();
        m_focusChain = { m_first };
        if (!m_second->isHidden())
            m_focusChain.append(m_second);
        addButton(no, [this] { cancel(); });
        addButton(ok, [this] { submit(); });
        break;
    case SecretChannel::kAskConfirm:
        addButton(no, [this] { cancel(); }); // focus starts here: Enter alone says no
        addButton(ok, [this] { emit answeredSecret(QByteArray()); });
        break;
    default: // a message, or a kind this B.QS does not know: one button that only closes it
        addButton(ok, [this] {
            if (m_prompt.askKind == SecretChannel::kAskMessage)
                emit answeredSecret(QByteArray());
            else
                cancel();
        });
        break;
    }
}

namespace {

QString triesText(int tries)
{
    if (tries == 1)
        return SecretPromptView::tr("One try is left before the card locks.");
    if (tries > 1)
        return SecretPromptView::tr("%1 tries left.").arg(tries);
    return {};
}

} // namespace

void SecretPromptView::showSshSign(const SecretChannel::Prompt &prompt)
{
    m_title->setText(tr("An SSH login with your smart card"));
    const QString key = prompt.keyLabel.isEmpty() ? tr("your card's key") : tr("the key ‘%1’").arg(prompt.keyLabel);
    const QString program = prompt.starter.isEmpty() && prompt.starterName.isEmpty()
            ? prompt.exe
            : tr("%1, started by %2,").arg(prompt.exe, who(prompt.starter, prompt.starterName));
    QString from = prompt.host.isEmpty()
            ? tr("%1 wants to log in as “%2” to a host that known_hosts does not confirm, with %3.")
                      .arg(program, prompt.user, key)
            : tr("%1 wants to log in as “%2” to %3 with %4.").arg(program, prompt.user, prompt.host, key);
    from += QLatin1Char('\n') + tr("Host key: %1").arg(prompt.fingerprint);
    m_from->setText(from);
    m_from->show();
    if (prompt.askPin) {
        QString text = tr("Type the card's PIN to allow it.");
        if (const QString tries = triesText(prompt.tries); !tries.isEmpty())
            text += QLatin1Char(' ') + tries;
        m_message->setText(text);
        m_first->setPlaceholderText(tr("PIN"));
        m_first->setMaxLength(kMaxCardPin);
        m_first->show();
        m_focusChain = { m_first };
    } else {
        m_message->setText(QString());
    }
    addButton(tr("Deny"), [this] { answerSsh(0); });
    addButton(tr("Allow once"), [this] { answerSsh(1); });
    if (prompt.untilLock)
        addButton(tr("Allow until locked"), [this] { answerSsh(2); });
}

// A yes needs the PIN when it was asked for: 6 to 8 characters, or the prompt stays.
void SecretPromptView::answerSsh(uint8_t consent)
{
    if (consent == 0 || !m_prompt.askPin) {
        clearFields();
        emit answeredSsh(consent, std::nullopt);
        return;
    }
    QByteArray pin = m_first->text().toUtf8();
    if (pin.size() < kMinCardPin || pin.size() > kMaxCardPin) {
        showError(tr("The card's PIN has %1 to %2 characters.").arg(kMinCardPin).arg(kMaxCardPin));
        focusAt(0);
        return;
    }
    clearFields();
    emit answeredSsh(consent, std::move(pin));
}

void SecretPromptView::setMark(const SecretMark &mark)
{
    m_mark = mark;
    update();
}

bool SecretPromptView::showsMark() const
{
    return m_mark && m_prompt.type != 0 && !isAsk();
}

QPushButton *SecretPromptView::addButton(const QString &text, std::function<void()> action)
{
    auto *button = new QPushButton(text, this);
    button->setAutoDefault(false); // the Enter-cancels-Cancel trap of the polkit dialog
    connect(button, &QPushButton::clicked, this, [this, action = std::move(action)] {
        if (acceptsInput())
            action();
    });
    m_buttonRow->addWidget(button);
    m_buttons.append(button);
    return button;
}

bool SecretPromptView::acceptsInput() const
{
    return m_shownAt.isValid() && m_shownAt.elapsed() >= m_guard.count();
}

bool SecretPromptView::handleKey(QKeyEvent *event)
{
    if (!acceptsInput() || m_focusChain.isEmpty())
        return true;
    QWidget *focused = m_focusChain.value(m_focus);
    auto *button = qobject_cast<QPushButton *>(focused);
    switch (event->key()) {
    case Qt::Key_Escape:
        cancel();
        return true;
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        moveFocus(event->key() == Qt::Key_Tab && !event->modifiers().testFlag(Qt::ShiftModifier) ? 1 : -1);
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (button)
            button->click();
        else if (focused == m_first && !m_second->isHidden())
            focusAt(int(m_focusChain.indexOf(m_second)));
        else
            submit();
        return true;
    case Qt::Key_Space:
        if (button) {
            button->click();
            return true;
        }
        break;
    default:
        break;
    }
    if (auto *field = qobject_cast<QLineEdit *>(focused))
        QCoreApplication::sendEvent(field, event);
    return true;
}

void SecretPromptView::focusAt(int index)
{
    if (m_focusChain.isEmpty())
        return;
    m_focus = qBound(0, index, int(m_focusChain.size()) - 1);
    QWidget *focused = m_focusChain.at(m_focus);
    // A shell layer is never an active window, so Qt draws no focus: the focused button is shown
    // as the default one instead.
    for (QPushButton *button : std::as_const(m_buttons))
        button->setDefault(button == focused);
    focused->setFocus();
    update();
}

void SecretPromptView::moveFocus(int step)
{
    const int count = int(m_focusChain.size());
    if (count)
        focusAt((m_focus + step + count) % count);
}

void SecretPromptView::cancel()
{
    clearFields();
    if (isSsh())
        emit answeredSsh(0, std::nullopt);
    else if (SecretChannel::takesSecret(m_prompt.type))
        emit answeredSecret(std::nullopt);
    else
        emit answeredConsent(0);
}

void SecretPromptView::submit()
{
    const QString first = m_first->text();
    if (isSsh()) {
        if (!first.isEmpty())
            answerSsh(1); // Enter after typing the PIN: the deliberate yes, once
        return;
    }
    if (isAsk()) {
        // A program's question: an empty answer is an answer; at most what the channel carries.
        if (!m_second->isHidden() && m_second->text() != first) {
            showError(tr("The two entries differ."));
            m_second->clear();
            focusAt(int(m_focusChain.indexOf(m_second)));
            return;
        }
        QByteArray answer = first.toUtf8();
        if (answer.size() > SecretChannel::kMaxAskAnswer) {
            showError(tr("That is too long: at most %1 bytes.").arg(SecretChannel::kMaxAskAnswer));
            return;
        }
        clearFields();
        emit answeredSecret(std::move(answer));
        return;
    }
    if (first.isEmpty())
        return;
    if (m_prompt.type == SecretChannel::kCardSecretPrompt) {
        if (isNewCardValue(m_prompt) && m_second->text() != first) {
            showError(tr("The two entries differ."));
            m_second->clear();
            focusAt(int(m_focusChain.indexOf(m_second)));
            return;
        }
        if (const QString error = cardValueError(m_prompt, first); !error.isEmpty()) {
            showError(error);
            clearFields();
            focusAt(0);
            return;
        }
    }
    if (m_prompt.type == SecretChannel::kNewSecretPrompt) {
        if (m_second->text() != first) {
            showError(tr("The two entries differ."));
            m_second->clear();
            focusAt(int(m_focusChain.indexOf(m_second)));
            return;
        }
        const qsizetype limit = m_prompt.custody == SecretChannel::kCustodyTpm ? kMaxTpmPin : kMaxSecret;
        if (first.toUtf8().size() > limit) {
            showError(tr("That is too long: at most %1 bytes.").arg(limit));
            return;
        }
    }
    QByteArray secret = first.toUtf8();
    clearFields();
    emit answeredSecret(std::move(secret));
}

void SecretPromptView::showError(const QString &error)
{
    m_error->setText(error);
    m_error->show();
    resize(sizeHint());
    invalidate();
    emit sizeChanged();
}

void SecretPromptView::clearFields()
{
    m_first->clear();
    m_second->clear();
}

bool SecretPromptView::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonPress && (watched == m_first || watched == m_second))
        focusAt(int(m_focusChain.indexOf(static_cast<QWidget *>(watched))));
    return ShellWidget::eventFilter(watched, event);
}

void SecretPromptView::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    const QRect f = rect();
    painter.fillRect(f, isAsk() ? look::panel().lighter(106) : look::panel());
    painter.fillRect(QRect(f.left(), f.top(), f.width(), 1), look::frameEdge());
    painter.fillRect(QRect(f.left(), f.top(), 1, f.height()), look::frameEdge());
    painter.fillRect(QRect(f.left(), f.bottom(), f.width(), 1), look::frameEdge());
    painter.fillRect(QRect(f.right(), f.top(), 1, f.height()), look::frameEdge());
    painter.fillRect(QRect(f.left() + 1, f.top() + 1, f.width() - 2, 1), look::menuInnerLight());
    painter.fillRect(QRect(f.left() + 1, f.top() + 1, 1, f.height() - 2), look::menuInnerLight());
    painter.fillRect(QRect(f.left() + 1, f.bottom() - 1, f.width() - 2, 1), look::menuInnerShadow());
    painter.fillRect(QRect(f.right() - 1, f.top() + 1, 1, f.height() - 2), look::menuInnerShadow());
    if (isAsk() && m_message->isVisible()) {
        // The program's words, set apart as a quotation.
        const QRect q = m_message->geometry();
        painter.fillRect(QRect(q.left(), q.top(), 3, q.height()), look::frameEdge());
    }
    if (showsMark()) {
        const QRect t = m_title->geometry();
        paintSecretMark(painter, QRectF(f.right() - 16 - 22, t.center().y() - 11, 22, 22), *m_mark);
    }
}

} // namespace bqs::shell
