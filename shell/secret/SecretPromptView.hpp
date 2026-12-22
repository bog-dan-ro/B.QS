#pragma once

#include "shell/ShellWidget.hpp"

#include "session/Mark.hpp" // BSecret::Session
#include "session/Prompt.hpp"

#include <QElapsedTimer>
#include <QList>

#include <chrono>
#include <expected>
#include <optional>

class QBoxLayout;
class QKeyEvent;
class QLabel;
class QLineEdit;
class QPushButton;

namespace bqs::shell {

/*!
 * A B.Secret prompt, drawn by B.QS itself (B.Secret decision 6). What it says, what its fields take and what its
 * buttons do comes from B.Secret's library as a bsecret::session::Prompt (B.Secret docs/session.md); this view draws
 * any of them and does not know which one it is, so a new prompt type of B.Secret needs nothing here.
 *
 * It is a shell layer, so no Wayland client can draw over it, read it or type into it: the shell sends it every key
 * while it is up. Input that arrives within the input guard of the prompt appearing is dropped, so a key or click
 * meant for a window cannot answer it.
 *
 * B.Secret's own prompts carry the session's mark; another program's question never does, and its text is drawn as a
 * quotation. Every text is shown as plain text, never as rich text.
 */
class SecretPromptView final : public ShellWidget
{
    Q_OBJECT

public:
    explicit SecretPromptView(QWidget *parent = nullptr);

    void showPrompt(const bsecret::session::Prompt &prompt);
    //! The session's mark, drawn on B.Secret's own prompts.
    void setMark(const bsecret::session::Mark &mark);
    //! Whether the prompt shown carries the mark (B.Secret's own) or not (another program's, or no mark set).
    bool showsMark() const;

    //! Every key while the prompt is up; always consumed.
    bool handleKey(QKeyEvent *event);
    //! False during the input guard: clicks are dropped too.
    bool acceptsInput() const;
    void setInputGuard(std::chrono::milliseconds guard) { m_guard = guard; }

    QSize sizeHint() const override;

Q_SIGNALS:
    void answered(const bsecret::session::Answer &answer);
    //! The prompt changed its size (a new prompt, an error line): place it again.
    void sizeChanged();

protected:
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void focusAt(int index);
    void moveFocus(int step);
    QStringList typed() const;
    void act(const std::expected<bsecret::session::Answer, bsecret::session::Refusal> &result);
    void showError(const QString &error);
    void clearFields(int from = 0);

    std::optional<bsecret::session::Prompt> m_prompt;
    QLabel *m_title = nullptr;
    QLabel *m_from = nullptr; // who asks
    QLabel *m_message = nullptr;
    QLabel *m_secretText = nullptr; // a recovery key
    QList<QLineEdit *> m_fields; // both, shown as the prompt needs them
    QLabel *m_error = nullptr;
    QBoxLayout *m_buttonRow = nullptr;
    QList<QPushButton *> m_buttons;
    QList<QWidget *> m_focusChain;
    int m_focus = 0;
    QElapsedTimer m_shownAt;
    std::chrono::milliseconds m_guard{ 500 };
    std::optional<bsecret::session::Mark> m_mark;
};

} // namespace bqs::shell
