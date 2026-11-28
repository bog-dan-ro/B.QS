#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace bqs::polkit {

/*!
 * The window a polkit authentication request is answered in.
 *
 * It is only a view: it shows polkit's own message, lets the user pick which of
 * the offered identities (administrators) to authenticate as, and hands back what
 * is typed into the field PAM asked for. The conversation itself belongs to
 * Listener, so this class links nothing from polkit and is tested on its own.
 */
class AuthDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit AuthDialog(QWidget *parent = nullptr);

    //! What is being authorized: polkit's message, the action id, and a themed icon name (may be empty).
    void setRequest(const QString &message, const QString &actionId, const QString &iconName);

    //! "key: value" lines from the action's details (for udisks, the device being mounted); hidden when empty.
    void setDetails(const QStringList &lines);

    //! The identities polkit offered, by display name; \a current is the one selected. One entry hides the chooser.
    void setIdentities(const QStringList &names, int current);

    //! PAM asked for \a prompt: enable the field, with \a echo false for a password.
    void setPrompt(const QString &prompt, bool echo);

    //! A line under the field: PAM's info text, or the reason the last attempt failed.
    void setStatus(const QString &text, bool error);

    //! Disable input while PAM checks what was entered.
    void setBusy();

    //! Close without emitting cancelled(): the request ended, or the caller cancelled it.
    void dismiss();

    //! The text in the answer field, for tests.
    QString response() const;

Q_SIGNALS:
    void responseEntered(const QString &response);
    void identityChosen(int index);
    //! The user closed the window, pressed Cancel or Escape.
    void cancelled();

public Q_SLOTS:
    void reject() override;

private:
    void submit();

    QLabel *m_icon = nullptr;
    QLabel *m_message = nullptr;
    QLabel *m_action = nullptr;
    QLabel *m_details = nullptr;
    QLabel *m_identityLabel = nullptr;
    QComboBox *m_identity = nullptr;
    QLabel *m_prompt = nullptr;
    QLineEdit *m_field = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_ok = nullptr;
    QPushButton *m_cancel = nullptr;
    bool m_dismissing = false;
};

} // namespace bqs::polkit
