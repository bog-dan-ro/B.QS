#pragma once

#include "shell/ShellWidget.hpp"
#include "shell/secret/SecretChannel.hpp"
#include "shell/secret/SecretMark.hpp"

#include <QElapsedTimer>
#include <QList>

#include <chrono>
#include <functional>
#include <optional>

class QBoxLayout;
class QKeyEvent;
class QLabel;
class QLineEdit;
class QPushButton;

namespace bqs::shell {

/*!
 * A B.Secret prompt, drawn by B.QS itself (B.Secret decision 6): unlocking the vault, a consent to
 * release a secret, and the enrolment steps - confirming the custodies, choosing a PIN or a
 * passphrase, writing down the recovery key - and a change of the custodies (confirming it, and
 * keeping the recovery key through a new master key or getting a new one), and the values of the
 * manager's smart card operations (the current PIN or PUK with its tries, a new one asked twice,
 * the management key), each named with its operation.
 *
 * It is a shell layer, so no Wayland client can draw over it, read it or type into it: the shell
 * sends it every key while it is up. Input that arrives within the input guard of the prompt
 * appearing is dropped, so a key or click meant for a window cannot answer it. A consent or an
 * enrolment step starts on its "no" button: Enter alone does not say yes.
 *
 * A signature for ssh (B.Secret's SSH agent) names the program, who started it, the account and the host
 * (by name only when B.Secret confirmed it, and always by its key's fingerprint); with the card PIN asked
 * too, Enter in the PIN field allows once, otherwise the prompt starts on Deny.
 *
 * B.Secret's own prompts carry the session's mark; another program's question (Ask) never does. An Ask
 * is drawn apart: B.QS's line naming the requester and who started it, then the program's own text as a
 * quotation. Every text a program supplies is shown as plain text, never as rich text.
 */
class SecretPromptView final : public ShellWidget
{
    Q_OBJECT

public:
    explicit SecretPromptView(QWidget *parent = nullptr);

    void showPrompt(const SecretChannel::Prompt &prompt);
    const SecretChannel::Prompt &prompt() const { return m_prompt; }
    //! The session's mark, drawn on B.Secret's own prompts.
    void setMark(const SecretMark &mark);
    //! Whether the prompt shown carries the mark (B.Secret's own) or not (an Ask, or no mark set).
    bool showsMark() const;

    //! Every key while the prompt is up; always consumed.
    bool handleKey(QKeyEvent *event);
    //! False during the input guard: clicks are dropped too.
    bool acceptsInput() const;
    void setInputGuard(std::chrono::milliseconds guard) { m_guard = guard; }

    QSize sizeHint() const override;

Q_SIGNALS:
    //! Unlock, NewSecret, Ask, CardSecret or RecoveryChoice: the secret typed (an Ask confirmation's yes, and a
    //! RecoveryChoice's "new key": empty), or nothing for cancel / no.
    void answeredSecret(std::optional<QByteArray> secret);
    //! Consent, ConfirmEnrol, ShowSecret, ConfirmSso, ManagerAccess, ConfirmCustody: 0 no, 1 yes (once), 2 yes until
    //! lock, 3 always for this program (a Consent that offered it).
    void answeredConsent(uint8_t consent);
    //! SshSign: the consent as above and the PIN typed (only when asked, never with a no).
    void answeredSsh(uint8_t consent, std::optional<QByteArray> pin);
    //! The prompt changed its size (a new prompt, an error line): place it again.
    void sizeChanged();

protected:
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QPushButton *addButton(const QString &text, std::function<void()> action);
    void focusAt(int index);
    void moveFocus(int step);
    void cancel();
    void submit();
    void showError(const QString &error);
    void clearFields();
    void showAsk(const SecretChannel::Prompt &prompt);
    void showSshSign(const SecretChannel::Prompt &prompt);
    void answerSsh(uint8_t consent);
    bool isAsk() const { return m_prompt.type == SecretChannel::kAskPrompt; }
    bool isSsh() const { return m_prompt.type == SecretChannel::kSshSignPrompt; }

    SecretChannel::Prompt m_prompt;
    QLabel *m_title = nullptr;
    QLabel *m_from = nullptr; // Ask: who asks, written by B.QS
    QLabel *m_message = nullptr; // Ask: the program's text, drawn as a quotation
    QLabel *m_secretText = nullptr; // the recovery key
    QLineEdit *m_first = nullptr;
    QLineEdit *m_second = nullptr;
    QLabel *m_error = nullptr;
    QBoxLayout *m_buttonRow = nullptr;
    QList<QPushButton *> m_buttons;
    QList<QWidget *> m_focusChain;
    int m_focus = 0;
    QElapsedTimer m_shownAt;
    std::chrono::milliseconds m_guard{ 500 };
    std::optional<SecretMark> m_mark;
};

} // namespace bqs::shell
