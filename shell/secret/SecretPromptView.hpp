#pragma once

#include "shell/ShellWidget.hpp"
#include "shell/secret/SecretChannel.hpp"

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
 * passphrase, writing down the recovery key.
 *
 * It is a shell layer, so no Wayland client can draw over it, read it or type into it: the shell
 * sends it every key while it is up. Input that arrives within the input guard of the prompt
 * appearing is dropped, so a key or click meant for a window cannot answer it. A consent or an
 * enrolment step starts on its "no" button: Enter alone does not say yes.
 */
class SecretPromptView final : public ShellWidget
{
    Q_OBJECT

public:
    explicit SecretPromptView(QWidget *parent = nullptr);

    void showPrompt(const SecretChannel::Prompt &prompt);
    const SecretChannel::Prompt &prompt() const { return m_prompt; }

    //! Every key while the prompt is up; always consumed.
    bool handleKey(QKeyEvent *event);
    //! False during the input guard: clicks are dropped too.
    bool acceptsInput() const;
    void setInputGuard(std::chrono::milliseconds guard) { m_guard = guard; }

    QSize sizeHint() const override;

Q_SIGNALS:
    //! Unlock or NewSecret: the secret typed, or nothing for cancel.
    void answeredSecret(std::optional<QByteArray> secret);
    //! Consent, ConfirmEnrol, ShowSecret: 0 no, 1 yes (once), 2 yes until lock.
    void answeredConsent(uint8_t consent);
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

    SecretChannel::Prompt m_prompt;
    QLabel *m_title = nullptr;
    QLabel *m_message = nullptr;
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
};

} // namespace bqs::shell
