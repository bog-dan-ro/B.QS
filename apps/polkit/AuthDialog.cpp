#include "apps/polkit/AuthDialog.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace bqs::polkit {

AuthDialog::AuthDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("Authentication Required"));
    setModal(false);

    m_icon = new QLabel;
    m_icon->setFixedSize(32, 32);
    m_icon->setScaledContents(true);
    m_message = new QLabel;
    m_message->setWordWrap(true);
    m_message->setTextFormat(Qt::PlainText);
    m_action = new QLabel;
    m_action->setTextFormat(Qt::PlainText);
    m_action->setTextInteractionFlags(Qt::TextSelectableByMouse);

    m_details = new QLabel;
    m_details->setTextFormat(Qt::PlainText);
    m_details->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_details->hide();

    m_identityLabel = new QLabel(tr("Authenticate as:"));
    m_identity = new QComboBox;
    m_prompt = new QLabel;
    m_prompt->setTextFormat(Qt::PlainText);
    m_field = new QLineEdit;
    m_field->setEnabled(false);
    m_status = new QLabel;
    m_status->setWordWrap(true);
    m_status->setTextFormat(Qt::PlainText);

    auto *buttons = new QDialogButtonBox;
    m_ok = buttons->addButton(tr("OK"), QDialogButtonBox::AcceptRole);
    m_cancel = buttons->addButton(tr("Cancel"), QDialogButtonBox::RejectRole);
    m_ok->setDefault(true);
    m_ok->setEnabled(false);
    // A button that takes the focus becomes the dialog's default button. Submitting disables
    // the field, the focus moves on to the next button, and the Enter that submitted then
    // reaches QDialog::keyPressEvent and presses it. Cancel must never be that button.
    m_cancel->setAutoDefault(false);

    auto *header = new QHBoxLayout;
    header->addWidget(m_icon, 0, Qt::AlignTop);
    auto *text = new QVBoxLayout;
    text->addWidget(m_message);
    text->addWidget(m_action);
    text->addWidget(m_details);
    header->addLayout(text, 1);

    auto *form = new QFormLayout;
    form->addRow(m_identityLabel, m_identity);
    form->addRow(m_prompt, m_field);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(header);
    layout->addLayout(form);
    layout->addWidget(m_status);
    layout->addWidget(buttons);
    setMinimumWidth(380);

    connect(m_ok, &QPushButton::clicked, this, &AuthDialog::submit);
    connect(m_field, &QLineEdit::returnPressed, this, &AuthDialog::submit);
    connect(m_cancel, &QPushButton::clicked, this, &AuthDialog::reject);
    connect(m_identity, &QComboBox::activated, this, &AuthDialog::identityChosen);
    setIdentities({}, 0);
}

void AuthDialog::setRequest(const QString &message, const QString &actionId, const QString &iconName)
{
    m_message->setText(message);
    m_action->setText(actionId);
    m_action->setVisible(!actionId.isEmpty());
    const QIcon icon = iconName.isEmpty() ? QIcon() : QIcon::fromTheme(iconName);
    m_icon->setPixmap((icon.isNull() ? QIcon::fromTheme(QStringLiteral("dialog-password")) : icon).pixmap(32, 32));
    m_status->clear();
}

void AuthDialog::setDetails(const QStringList &lines)
{
    m_details->setText(lines.join(QLatin1Char('\n')));
    m_details->setVisible(!lines.isEmpty());
}

void AuthDialog::setIdentities(const QStringList &names, int current)
{
    m_identity->blockSignals(true);
    m_identity->clear();
    m_identity->addItems(names);
    if (current >= 0 && current < names.size())
        m_identity->setCurrentIndex(current);
    m_identity->blockSignals(false);
    const bool choose = names.size() > 1;
    m_identity->setVisible(choose);
    m_identityLabel->setVisible(choose);
}

void AuthDialog::setPrompt(const QString &prompt, bool echo)
{
    m_prompt->setText(prompt);
    m_field->clear();
    m_field->setEchoMode(echo ? QLineEdit::Normal : QLineEdit::Password);
    m_field->setEnabled(true);
    m_ok->setEnabled(true);
    m_field->setFocus();
}

void AuthDialog::setStatus(const QString &text, bool error)
{
    m_status->setText(text);
    // A palette role, not a colour of ours: the B.QS style owns what "error" looks like.
    QPalette palette = m_status->palette();
    palette.setColor(QPalette::WindowText, error ? QColor(0xa0, 0x20, 0x20) : palette.color(QPalette::WindowText));
    m_status->setPalette(palette);
}

void AuthDialog::setBusy()
{
    m_field->setEnabled(false);
    m_ok->setEnabled(false);
}

void AuthDialog::dismiss()
{
    m_dismissing = true;
    hide();
    m_field->clear();
    m_dismissing = false;
}

QString AuthDialog::response() const
{
    return m_field->text();
}

void AuthDialog::reject()
{
    if (m_dismissing)
        return;
    m_field->clear();
    hide();
    emit cancelled();
}

void AuthDialog::submit()
{
    if (!m_field->isEnabled())
        return;
    const QString response = m_field->text();
    m_field->clear();
    setBusy();
    emit responseEntered(response);
}

} // namespace bqs::polkit
