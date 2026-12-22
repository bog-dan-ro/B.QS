#include "shell/secret/SecretPromptView.hpp"

#include "decorations/BeLook.hpp"
#include "shell/secret/SecretMark.hpp"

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
    m_fields = { new QLineEdit(this), new QLineEdit(this) };
    for (QLineEdit *field : std::as_const(m_fields))
        field->installEventFilter(this);
    m_error = new QLabel(this);
    m_error->setFont(bold);
    m_error->setWordWrap(true);
    // Labels, executable paths and other programs' questions come from programs: never rich text.
    for (QLabel *label : { m_title, m_from, m_message, m_secretText, m_error })
        label->setTextFormat(Qt::PlainText);

    layout->addWidget(m_title);
    layout->addWidget(m_from);
    layout->addWidget(m_message);
    layout->addWidget(m_secretText);
    for (QLineEdit *field : std::as_const(m_fields))
        layout->addWidget(field);
    layout->addWidget(m_error);
    m_buttonRow = new QHBoxLayout;
    m_buttonRow->setSpacing(8);
    layout->addLayout(m_buttonRow);
}

QSize SecretPromptView::sizeHint() const
{
    return QSize(kWidth, layout()->totalHeightForWidth(kWidth));
}

void SecretPromptView::showPrompt(const bsecret::session::Prompt &prompt)
{
    m_prompt = prompt;
    qDeleteAll(m_buttons);
    m_buttons.clear();
    while (QLayoutItem *item = m_buttonRow->takeAt(0))
        delete item;
    m_buttonRow->addStretch();
    m_focusChain.clear();
    clearFields();

    m_title->setText(prompt.title);
    m_from->setText(prompt.from);
    m_from->setVisible(!prompt.from.isEmpty());
    m_message->setText(prompt.text);
    m_message->setIndent(prompt.quoted ? 12 : -1); // room for the quotation bar
    m_secretText->setText(prompt.secret);
    m_secretText->setVisible(!prompt.secret.isEmpty());
    m_error->setText(prompt.error);
    m_error->setVisible(!prompt.error.isEmpty());
    for (qsizetype i = 0; i < m_fields.size(); ++i) {
        QLineEdit *field = m_fields.at(i);
        field->setVisible(i < prompt.fields.size());
        if (i >= prompt.fields.size())
            continue;
        const auto &[placeholder, maxLength, hidden] = prompt.fields.at(i);
        field->setPlaceholderText(placeholder);
        field->setMaxLength(maxLength);
        field->setEchoMode(hidden ? QLineEdit::Password : QLineEdit::Normal);
        m_focusChain.append(field);
    }
    for (int i = 0; i < int(prompt.buttons.size()); ++i) {
        auto *button = new QPushButton(prompt.buttons.at(i).text, this);
        button->setAutoDefault(false); // the Enter-cancels-Cancel trap of the polkit dialog
        connect(button, &QPushButton::clicked, this, [this, i] {
            if (acceptsInput())
                act(m_prompt->press(i, typed()));
        });
        m_buttonRow->addWidget(button);
        m_buttons.append(button);
        m_focusChain.append(button);
    }
    focusAt(prompt.focus);
    resize(sizeHint());
    m_shownAt.start();
    invalidate();
    emit sizeChanged();
}

void SecretPromptView::setMark(const bsecret::session::Mark &mark)
{
    m_mark = mark;
    update();
}

bool SecretPromptView::showsMark() const
{
    return m_mark && m_prompt && m_prompt->marked;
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
        act(m_prompt->cancel());
        return true;
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        moveFocus(event->key() == Qt::Key_Tab && !event->modifiers().testFlag(Qt::ShiftModifier) ? 1 : -1);
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (button)
            button->click();
        else if (m_focus + 1 < m_prompt->fields.size())
            focusAt(m_focus + 1);
        else
            act(m_prompt->submit(typed()));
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

QStringList SecretPromptView::typed() const
{
    QStringList texts;
    for (qsizetype i = 0; i < m_prompt->fields.size(); ++i)
        texts.append(m_fields.at(i)->text());
    return texts;
}

void SecretPromptView::act(const std::expected<bsecret::session::Answer, bsecret::session::Refusal> &result)
{
    if (result) {
        clearFields();
        emit answered(*result);
        return;
    }
    const bsecret::session::Refusal &refusal = result.error();
    if (!refusal.error.isEmpty())
        showError(refusal.error);
    clearFields(refusal.clearFrom);
    if (refusal.focus >= 0)
        focusAt(refusal.focus);
}

void SecretPromptView::showError(const QString &error)
{
    m_error->setText(error);
    m_error->show();
    resize(sizeHint());
    invalidate();
    emit sizeChanged();
}

void SecretPromptView::clearFields(int from)
{
    for (qsizetype i = from; i < m_fields.size(); ++i)
        m_fields.at(i)->clear();
}

bool SecretPromptView::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonPress) {
        if (const qsizetype index = m_focusChain.indexOf(static_cast<QWidget *>(watched)); index >= 0)
            focusAt(int(index));
    }
    return ShellWidget::eventFilter(watched, event);
}

void SecretPromptView::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    const QRect f = rect();
    const bool quoted = m_prompt && m_prompt->quoted;
    painter.fillRect(f, quoted ? look::panel().lighter(106) : look::panel());
    painter.fillRect(QRect(f.left(), f.top(), f.width(), 1), look::frameEdge());
    painter.fillRect(QRect(f.left(), f.top(), 1, f.height()), look::frameEdge());
    painter.fillRect(QRect(f.left(), f.bottom(), f.width(), 1), look::frameEdge());
    painter.fillRect(QRect(f.right(), f.top(), 1, f.height()), look::frameEdge());
    painter.fillRect(QRect(f.left() + 1, f.top() + 1, f.width() - 2, 1), look::menuInnerLight());
    painter.fillRect(QRect(f.left() + 1, f.top() + 1, 1, f.height() - 2), look::menuInnerLight());
    painter.fillRect(QRect(f.left() + 1, f.bottom() - 1, f.width() - 2, 1), look::menuInnerShadow());
    painter.fillRect(QRect(f.right() - 1, f.top() + 1, 1, f.height() - 2), look::menuInnerShadow());
    if (quoted && m_message->isVisible()) {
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
