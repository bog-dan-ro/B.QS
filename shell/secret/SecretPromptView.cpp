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

namespace bqs::shell {

namespace {

constexpr int kWidth = 420;
constexpr qsizetype kMaxSecret = 64; // B.Secret's prompt answers carry at most 64 bytes
constexpr qsizetype kMaxTpmPin = 32; // a TPM authValue is at most a SHA-256 digest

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

    layout->addWidget(m_title);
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
    m_first->hide();
    m_second->hide();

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
    resize(sizeHint());
    m_shownAt.start();
    invalidate();
    emit sizeChanged();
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
        else if (focused == m_first && m_second->isVisible())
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
    if (SecretChannel::takesSecret(m_prompt.type))
        emit answeredSecret(std::nullopt);
    else
        emit answeredConsent(0);
}

void SecretPromptView::submit()
{
    const QString first = m_first->text();
    if (first.isEmpty())
        return;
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
    painter.fillRect(f, look::panel());
    painter.fillRect(QRect(f.left(), f.top(), f.width(), 1), look::frameEdge());
    painter.fillRect(QRect(f.left(), f.top(), 1, f.height()), look::frameEdge());
    painter.fillRect(QRect(f.left(), f.bottom(), f.width(), 1), look::frameEdge());
    painter.fillRect(QRect(f.right(), f.top(), 1, f.height()), look::frameEdge());
    painter.fillRect(QRect(f.left() + 1, f.top() + 1, f.width() - 2, 1), look::menuInnerLight());
    painter.fillRect(QRect(f.left() + 1, f.top() + 1, 1, f.height() - 2), look::menuInnerLight());
    painter.fillRect(QRect(f.left() + 1, f.bottom() - 1, f.width() - 2, 1), look::menuInnerShadow());
    painter.fillRect(QRect(f.right() - 1, f.top() + 1, 1, f.height() - 2), look::menuInnerShadow());
}

} // namespace bqs::shell
