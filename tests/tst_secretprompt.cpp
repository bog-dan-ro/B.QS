// B.Secret's prompts in B.QS: the view drawing what B.Secret's library makes of the core's prompts, the shell's
// modal routing, and the real bsecret-core and bsecret client end to end. The core is a fake one that speaks
// B.Secret's own codec, so a case covers the whole path: the core's message, what is drawn, the keys, the answer
// the core reads. The library's own tests are in B.Secret (tests/SessionTests.cpp). Built only with B.Secret
// (BQS_HAVE_BSECRET).
#include "decorations/BeDecoration.hpp"
#include "shell/Session.hpp"
#include "shell/Shell.hpp"
#include "shell/ShellWidget.hpp"
#include "shell/secret/SecretMark.hpp"
#include "shell/secret/SecretPromptView.hpp"
#include "wm/WindowManager.hpp"

#include "proto/Prompt.hpp" // B.Secret's codec: the fake core speaks it
#include "session/Channel.hpp"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <sys/socket.h>
#include <unistd.h>

using bqs::shell::SecretPromptView;
using bqs::shell::Shell;
using bqs::shell::ShellWidget;
using bsecret::session::Channel;
namespace proto = bsecret::proto;
namespace session = bsecret::session;

namespace {

void press(SecretPromptView &view, int key, const QString &text = {}, Qt::KeyboardModifiers modifiers = {})
{
    QKeyEvent event(QEvent::KeyPress, key, modifiers, text);
    QVERIFY(view.handleKey(&event));
}

void type(SecretPromptView &view, const QString &text)
{
    for (const QChar c : text)
        press(view, c.unicode() >= 'a' && c.unicode() <= 'z' ? Qt::Key_A + (c.unicode() - 'a') : c.unicode(), c);
}

QString textOf(const SecretPromptView &view)
{
    QString all;
    for (const QLabel *label : view.findChildren<QLabel *>())
        all += label->text() + QLatin1Char('\n');
    return all;
}

QStringList buttonTexts(const SecretPromptView &view)
{
    QStringList texts;
    for (const QPushButton *b : view.findChildren<QPushButton *>())
        texts.append(b->text());
    return texts;
}

// The core's end of a socketpair: sends prompts with B.Secret's encoder, reads answers with its decoder.
struct FakeCore
{
    int fd = -1;
    std::vector<uint8_t> buffer = std::vector<uint8_t>(proto::kMaxMessage);
    std::vector<uint8_t> answer;

    ~FakeCore()
    {
        if (fd >= 0)
            ::close(fd);
    }
    void send(uint32_t id, const proto::Prompt &p)
    {
        auto m = proto::encodePrompt(buffer, id, p);
        QVERIFY(m);
        QCOMPARE(::send(fd, m->data(), m->size(), MSG_NOSIGNAL), ssize_t(m->size()));
    }
    std::optional<proto::DecodedAnswer> receive()
    {
        answer.assign(proto::kMaxMessage, 0);
        const ssize_t n = recv(fd, answer.data(), answer.size(), MSG_DONTWAIT); // an answer is sent at once
        if (n <= 0)
            return std::nullopt;
        answer.resize(size_t(n));
        auto d = proto::decodeAnswer(answer);
        return d ? std::optional(*d) : std::nullopt;
    }
};

// A channel on one end of a socketpair, the fake core on the other.
Channel *pairedChannel(FakeCore &core, QObject *parent)
{
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0)
        return nullptr;
    core.fd = pair[1];
    return new Channel(pair[0], parent);
}

// A view on a channel, as the shell wires them, without the shell.
struct Prompted
{
    FakeCore core;
    SecretPromptView view;
    std::unique_ptr<Channel> channel{ pairedChannel(core, nullptr) };
    uint32_t id = 6;
    bool open = false;

    Prompted()
    {
        view.setInputGuard({});
        QObject::connect(channel.get(), &Channel::prompted, &view, [this](const session::Prompt &p) {
            view.showPrompt(p);
            open = true;
        });
        QObject::connect(&view, &SecretPromptView::answered, &view, [this](const session::Answer &a) {
            open = false;
            channel->answer(a);
        });
    }
    void show(const proto::Prompt &p)
    {
        if (open)
            press(view, Qt::Key_Escape);
        (void)core.receive();
        core.send(++id, p);
        QTRY_VERIFY(open);
    }
    //! What the core read: "none", "no", "yes", "until lock", "always", then a secret prompt's value.
    QString answer()
    {
        const auto a = core.receive();
        if (!a)
            return QStringLiteral("none");
        if (a->header.id != id || a->status)
            return QStringLiteral("wrong");
        static const QStringList kConsent{ QStringLiteral("no"), QStringLiteral("yes"), QStringLiteral("until lock"),
                                           QStringLiteral("always") };
        const auto value = [](bsecret::ByteView v) {
            return QLatin1Char(' ') + QString::fromStdString(bsecret::text(v));
        };
        if (const auto *secret = std::get_if<proto::UnlockAnswer>(&a->answer))
            return secret->cancelled ? kConsent.first() : kConsent.at(1) + value(secret->pin);
        if (const auto *ssh = std::get_if<proto::SshAnswer>(&a->answer))
            return kConsent.at(int(ssh->consent)) + value(ssh->pin);
        return kConsent.at(int(std::get<proto::Consent>(a->answer)));
    }
    QString text() const { return textOf(view); }
    void key(int k) { press(view, k); }
    void typed(const QString &t) { type(view, t); }
};

} // namespace

class tst_secretprompt : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void unlockTypedAndAnswered();
    void escapeCancels();
    void newSecretMustMatchAndFit();
    void consentStartsOnNo();
    void enrolmentSteps();
    void inputGuardDropsEarlyKeys();
    void drawsAnyPrompt();
    void shellIsModal();
    void askNamesRequesterAndQuotes();
    void askKinds();
    void markOnOwnPromptsOnly();
    void sshSignNamesProgramUserHost();
    void sshSignPinAndChoices();
    void singleSignOnPrompts();
    void managerAccessPrompt();
    void custodyPrompts();
    void cardSecretPrompt();
    void sessionSshEnvironment();
    void shellHidesMarkForScreenshot();
    void realCoreEndToEnd();

private:
    std::unique_ptr<QTemporaryDir> m_settings;
};

void tst_secretprompt::initTestCase()
{
    m_settings = std::make_unique<QTemporaryDir>();
    qputenv("BQS_SETTINGS_FILE", m_settings->filePath(QStringLiteral("settings.ini")).toUtf8());
    qputenv("BQS_DESKBAR_SETTINGS_FILE", m_settings->filePath(QStringLiteral("deskbar.ini")).toUtf8());
    ShellWidget::disableBackingStoreBlits();
}

void tst_secretprompt::unlockTypedAndAnswered()
{
    Prompted p;
    p.show(proto::UnlockPrompt{ 2, "main", 3 });
    QVERIFY(p.text().contains(QStringLiteral("main")));
    QVERIFY(p.text().contains(QStringLiteral("3 tries left")));
    p.typed(QStringLiteral("1234567"));
    p.key(Qt::Key_Backspace);
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("yes 123456"));

    p.show(proto::UnlockPrompt{ 2, "main", 1 });
    QVERIFY(p.text().contains(QStringLiteral("One try is left")));
    p.key(Qt::Key_Return); // nothing typed: nothing sent
    QCOMPARE(p.answer(), QStringLiteral("none"));
}

void tst_secretprompt::escapeCancels()
{
    Prompted p;
    p.show(proto::UnlockPrompt{ 4, "", -1 });
    p.typed(QStringLiteral("abc"));
    p.key(Qt::Key_Escape);
    QCOMPARE(p.answer(), QStringLiteral("no"));
    for (const QLineEdit *field : p.view.findChildren<QLineEdit *>())
        QVERIFY(field->text().isEmpty());
}

void tst_secretprompt::newSecretMustMatchAndFit()
{
    Prompted p;
    QSignalSpy resized(&p.view, &SecretPromptView::sizeChanged);
    p.show(proto::NewSecretPrompt{ 4 });
    p.typed(QStringLiteral("horse"));
    p.key(Qt::Key_Return); // to the second field
    p.typed(QStringLiteral("horsf"));
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("none"));
    QVERIFY(p.text().contains(QStringLiteral("differ")));
    QVERIFY(resized.size() >= 2); // the prompt and the error line
    p.typed(QStringLiteral("horse")); // the second field was cleared and has the focus
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("yes horse"));

    // A TPM PIN is an authValue: at most 32 bytes.
    p.show(proto::NewSecretPrompt{ 3 });
    const QString pin(33, QLatin1Char('a'));
    p.typed(pin);
    p.key(Qt::Key_Tab);
    p.typed(pin);
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("none"));
    QVERIFY(p.text().contains(QStringLiteral("at most 32 bytes")));
}

void tst_secretprompt::consentStartsOnNo()
{
    Prompted p;
    const proto::ConsentPrompt consent{ "/usr/bin/ksshaskpass", "ssh key", 4 };
    const QStringList want{ QStringLiteral("no"), QStringLiteral("yes"), QStringLiteral("until lock"),
                            QStringLiteral("no") };
    for (int tabs = 0; tabs < want.size(); ++tabs) {
        p.show(consent);
        QVERIFY(p.text().contains(QStringLiteral("/usr/bin/ksshaskpass")));
        QVERIFY(p.text().contains(QStringLiteral("ssh key")));
        for (int i = 0; i < tabs; ++i)
            p.key(Qt::Key_Tab);
        p.key(Qt::Key_Return);
        QCOMPARE(p.answer(), want.at(tabs));
    }
    p.show(consent);
    p.key(Qt::Key_Tab);
    p.key(Qt::Key_Escape); // Escape is no, wherever the focus is
    QCOMPARE(p.answer(), QStringLiteral("no"));
}

void tst_secretprompt::enrolmentSteps()
{
    Prompted p;
    p.show(proto::ConfirmEnrolPrompt{ "/usr/bin/bsecret", { { 2, "main" }, { 5, "" } } });
    QVERIFY(p.text().contains(QStringLiteral("the smart card “main”")));
    QVERIFY(p.text().contains(QStringLiteral("a recovery key")));
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("no")); // Enter alone: Cancel

    p.show(proto::ShowSecretPrompt{ 5, "AAAQ-EAYE-AUDA-OCAJ-BIFQ-YDIO-B4" });
    QVERIFY(p.text().contains(QStringLiteral("AAAQ-EAYE-AUDA-OCAJ-BIFQ-YDIO-B4")));
    p.key(Qt::Key_Tab);
    p.key(Qt::Key_Space);
    QCOMPARE(p.answer(), QStringLiteral("yes"));
}

void tst_secretprompt::inputGuardDropsEarlyKeys()
{
    Prompted p;
    p.view.setInputGuard(std::chrono::milliseconds(300));
    p.show(proto::ConsentPrompt{ "/x", "y", 4 });
    QVERIFY(!p.view.acceptsInput());
    p.key(Qt::Key_Tab);
    p.key(Qt::Key_Return); // a key meant for a window: dropped
    p.view.findChildren<QPushButton *>().at(1)->click(); // and a click
    QCOMPARE(p.answer(), QStringLiteral("none"));
    QTRY_VERIFY(p.view.acceptsInput());
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("no")); // and the Tab did not count either
}

// A prompt B.QS has never heard of is drawn from the model alone: every part, any number of buttons, its own focus.
void tst_secretprompt::drawsAnyPrompt()
{
    session::Prompt prompt;
    prompt.type = 0x02FF;
    prompt.title = QStringLiteral("A title");
    prompt.from = QStringLiteral("Who asks");
    prompt.text = QStringLiteral("What <b>for</b>");
    prompt.quoted = true;
    prompt.secret = QStringLiteral("AAAA-BBBB");
    prompt.error = QStringLiteral("Last time was wrong");
    prompt.fields = { { QStringLiteral("One"), 5, false }, { QStringLiteral("Two"), 7 } };
    prompt.buttons = { { QStringLiteral("a") },
                       { QStringLiteral("b") },
                       { QStringLiteral("c") },
                       { QStringLiteral("d"), session::Prompt::Role::Yes, 1, true } };
    prompt.focus = 4;
    prompt.enter = 3;

    SecretPromptView view;
    view.setInputGuard({});
    view.setMark(session::Mark{ 4, 5 });
    int answers = 0;
    connect(&view, &SecretPromptView::answered, this, [&] { ++answers; });
    view.showPrompt(prompt);
    for (const QString &part : { prompt.title, prompt.from, prompt.text, prompt.secret, prompt.error })
        QVERIFY(textOf(view).contains(part));
    for (const QLabel *label : view.findChildren<QLabel *>()) {
        QVERIFY(!label->isHidden());
        QCOMPARE(label->textFormat(), Qt::PlainText);
    }
    QVERIFY(view.showsMark());
    QCOMPARE(buttonTexts(view),
             QStringList({ QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d") }));
    QVERIFY(view.findChildren<QPushButton *>().at(2)->isDefault()); // the focus: two fields, then a, b, c
    const QList<QLineEdit *> fields = view.findChildren<QLineEdit *>();
    QCOMPARE(fields.at(0)->echoMode(), QLineEdit::Normal);
    QCOMPARE(fields.at(0)->maxLength(), 5);
    QCOMPARE(fields.at(1)->echoMode(), QLineEdit::Password);
    QCOMPARE(fields.at(1)->placeholderText(), QStringLiteral("Two"));
    press(view, Qt::Key_Tab);
    press(view, Qt::Key_Tab); // d, then around to the first field
    type(view, QStringLiteral("same"));
    press(view, Qt::Key_Return);
    type(view, QStringLiteral("same"));
    press(view, Qt::Key_Return); // the last field: d
    QCOMPARE(answers, 1);

    prompt.marked = false;
    prompt.fields.clear();
    prompt.secret.clear();
    view.showPrompt(prompt);
    QVERIFY(!view.showsMark());
    for (const QLineEdit *field : fields)
        QVERIFY(field->isHidden());
}

void tst_secretprompt::shellIsModal()
{
    bqs::deco::Decoration decoration(QApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    manager.setOutputSize(QSize(800, 600));
    Shell shell(&manager, QStringLiteral("wayland-bqs-secret-test"));
    shell.setOutputSize(QSize(800, 600));
    shell.setOutputGeometry(QRect(0, 0, 800, 600));
    FakeCore core;
    Channel *channel = pairedChannel(core, nullptr);
    QVERIFY(channel);
    shell.attachSecretChannel(channel);

    core.send(21, proto::UnlockPrompt{ 4, "", -1 });
    QTRY_VERIFY(shell.secretPrompt());
    SecretPromptView *view = shell.secretPrompt();
    view->setInputGuard({});
    const QList<Shell::Layer> layers = shell.layers();
    QCOMPARE(layers.last().widget, static_cast<ShellWidget *>(view)); // topmost
    const QRect geometry = layers.last().geometry;
    QVERIFY(QRect(0, 0, 800, 600).contains(geometry));
    QCOMPARE(geometry.left(), (800 - geometry.width()) / 2);
    QCOMPARE(geometry.top(), (600 - geometry.height()) / 2);

    QVERIFY(!shell.allowsScreenshot()); // a prompt can show a recovery key
    // A click outside does nothing and does not close it; every key goes to it.
    QVERIFY(shell.handlePointerPress(QPoint(5, 5), Qt::LeftButton));
    QVERIFY(shell.handlePointerRelease(QPoint(5, 5), Qt::LeftButton));
    QVERIFY(shell.secretPrompt());
    for (const char c : QByteArray("pass")) {
        QKeyEvent key(QEvent::KeyPress, Qt::Key_A + (c - 'a'), Qt::NoModifier, QString(QLatin1Char(c)));
        QVERIFY(shell.handleKeyPress(&key));
    }
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QVERIFY(shell.handleKeyPress(&enter));
    QVERIFY(!shell.secretPrompt());
    QVERIFY(shell.allowsScreenshot());
    const auto a = core.receive();
    QVERIFY(a);
    const auto &unlock = std::get<proto::UnlockAnswer>(a->answer);
    QCOMPARE(QByteArray(reinterpret_cast<const char *>(unlock.pin.data()), qsizetype(unlock.pin.size())), "pass");
    const QList<Shell::Layer> after = shell.layers();
    QVERIFY(std::none_of(after.cbegin(), after.cend(), [view](const Shell::Layer &l) { return l.widget == view; }));
}

namespace {

proto::AskPrompt askPrompt(proto::AskKind kind)
{
    return { "/usr/bin/bsecret-askpass",
             "/usr/bin/ssh-add",
             "ssh-add",
             "/usr/bin/bash",
             "bash",
             "",
             kind,
             "",
             "Enter passphrase for /home/u/.ssh/id_ecdsa:",
             "",
             "",
             "" };
}

proto::SshSignPrompt sshPrompt(bool askPin, bool untilLock, std::string_view host = "blade")
{
    return { "/usr/bin/ssh",
             "/usr/bin/bash",
             "bash",
             "bogdan",
             host,
             "SHA256:KiXIkranibh+mG8+jkJCstD4RM6Z2jiww1M2mHuI5qY",
             "PIV AUTH",
             askPin,
             int16_t(askPin ? 4 : -1),
             untilLock };
}

} // namespace

void tst_secretprompt::askNamesRequesterAndQuotes()
{
    Prompted p;
    proto::AskPrompt ask = askPrompt(proto::AskKind::Secret);
    ask.reported = "process 4242 (uid 1000) on dragon";
    p.show(ask);
    const QString text = p.text();
    QVERIFY(text.contains(QStringLiteral("/usr/bin/ssh-add, started by /usr/bin/bash, asks:")));
    QVERIFY(text.contains(QStringLiteral("It says it asks for process 4242 (uid 1000) on dragon.")));
    QVERIFY(text.contains(QStringLiteral("(through /usr/bin/bsecret-askpass)")));
    QVERIFY(text.contains(QStringLiteral("Enter passphrase for /home/u/.ssh/id_ecdsa:")));
    p.typed(QStringLiteral("pass"));
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("yes pass"));

    // Not identifiable: the name it gives itself, said to be its own. A program's text is never rich text.
    ask.requester = {};
    ask.requesterName = "gpg-agent";
    ask.starter = ask.starterName = {};
    ask.description = "<b>Type your B.Secret PIN</b><img src=\"/etc/x.png\">";
    p.show(ask);
    QVERIFY(p.text().contains(
            QStringLiteral("A program that cannot be identified (it calls itself “gpg-agent”) asks:")));
    QVERIFY(p.text().contains(QStringLiteral("<b>Type your B.Secret PIN</b>")));
    for (const QLabel *label : p.view.findChildren<QLabel *>())
        QCOMPARE(label->textFormat(), Qt::PlainText);
}

void tst_secretprompt::askKinds()
{
    Prompted p;
    // A confirmation starts on "no", with the program's labels; Tab + Enter says yes (no bytes).
    proto::AskPrompt confirm = askPrompt(proto::AskKind::Confirm);
    confirm.ok = "Take this one anyway";
    confirm.cancel = "Enter new passphrase";
    p.show(confirm);
    QCOMPARE(buttonTexts(p.view),
             QStringList({ QStringLiteral("Enter new passphrase"), QStringLiteral("Take this one anyway") }));
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("no"));
    p.show(confirm);
    p.key(Qt::Key_Tab);
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("yes "));

    // A new secret is typed twice; an empty answer is an answer; Text is visible.
    p.show(askPrompt(proto::AskKind::NewSecret));
    p.typed(QStringLiteral("ab"));
    p.key(Qt::Key_Return);
    p.typed(QStringLiteral("ac"));
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("none"));
    QVERIFY(p.text().contains(QStringLiteral("The two entries differ.")));
    p.typed(QStringLiteral("ab"));
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("yes ab"));
    p.show(askPrompt(proto::AskKind::Secret));
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("yes "));
    p.show(askPrompt(proto::AskKind::Text));
    QCOMPARE(p.view.findChild<QLineEdit *>()->echoMode(), QLineEdit::Normal);

    // A message: one button, any key that presses it says OK.
    p.show(askPrompt(proto::AskKind::Message));
    QCOMPARE(p.view.findChildren<QPushButton *>().size(), 1);
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("yes "));
    // Unlock after Text: its field hides what is typed again.
    p.show(proto::UnlockPrompt{ 4, "", -1 });
    QCOMPARE(p.view.findChild<QLineEdit *>()->echoMode(), QLineEdit::Password);
}

void tst_secretprompt::markOnOwnPromptsOnly()
{
    Prompted p;
    p.show(proto::UnlockPrompt{ 4, "", -1 });
    QVERIFY(!p.view.showsMark()); // no mark set yet
    p.view.setMark(session::Mark{ 4, 5 });
    using enum proto::CustodyChange;
    for (const proto::Prompt &own : std::initializer_list<proto::Prompt>{
                 proto::UnlockPrompt{ 4, "", -1 }, proto::ConsentPrompt{ "/x", "y", 4 },
                 proto::ConfirmEnrolPrompt{ "/x", { { 4, "" } } }, proto::NewSecretPrompt{ 4 },
                 proto::ShowSecretPrompt{ 5, "AAAA" }, sshPrompt(false, true), proto::ConfirmSsoPrompt{ "/x" },
                 proto::ManagerAccessPrompt{ "/x" }, proto::CardSecretPrompt{ "/x" },
                 proto::ConfirmCustodyPrompt{ "/x", true, { { Kept, 2, "w" } } }, proto::RecoveryChoicePrompt{} }) {
        p.show(own);
        QVERIFY(p.view.showsMark());
    }
    p.show(askPrompt(proto::AskKind::Secret));
    QVERIFY(!p.view.showsMark());
}

void tst_secretprompt::sshSignNamesProgramUserHost()
{
    Prompted p;
    p.show(sshPrompt(false, true));
    const QString text = p.text();
    QVERIFY2(text.contains(QStringLiteral(
                     "/usr/bin/ssh, started by /usr/bin/bash, wants to log in as “bogdan” to blade with the key ‘PIV AUTH’.")),
             qPrintable(text));
    QVERIFY(text.contains(QStringLiteral("Host key: SHA256:KiXIkranibh+mG8+jkJCstD4RM6Z2jiww1M2mHuI5qY")));
    // A host B.Secret could not confirm is not named: the fingerprint is all there is.
    p.show(sshPrompt(false, true, {}));
    QVERIFY(p.text().contains(QStringLiteral("to a host that known_hosts does not confirm, with the key")));
    // Not a requester the broker could identify: the name it gives itself, said so.
    auto anonymous = sshPrompt(false, false);
    anonymous.starter = {};
    anonymous.starterName = "<b>sh</b>";
    p.show(anonymous);
    QVERIFY(p.text().contains(QStringLiteral("a program that cannot be identified (it calls itself “<b>sh</b>”)")));
}

void tst_secretprompt::sshSignPinAndChoices()
{
    Prompted p;
    // The PIN kept, "until locked" offered: three buttons, the field hidden, Enter alone says no.
    p.show(sshPrompt(false, true));
    QCOMPARE(buttonTexts(p.view),
             QStringList(
                     { QStringLiteral("Deny"), QStringLiteral("Allow once"), QStringLiteral("Allow until locked") }));
    QVERIFY(p.view.findChild<QLineEdit *>()->isHidden());
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("no "));
    p.show(sshPrompt(false, true));
    p.key(Qt::Key_Tab);
    p.key(Qt::Key_Tab);
    p.key(Qt::Key_Return); // "Allow until locked"
    QCOMPARE(p.answer(), QStringLiteral("until lock "));

    // No vault unlocked: no "until locked"; the PIN asked, with the tries left.
    p.show(sshPrompt(true, false));
    QCOMPARE(buttonTexts(p.view), QStringList({ QStringLiteral("Deny"), QStringLiteral("Allow once") }));
    QVERIFY(p.text().contains(QStringLiteral("4 tries left.")));
    p.key(Qt::Key_Return); // an empty field: nothing
    QCOMPARE(p.answer(), QStringLiteral("none"));
    p.typed(QStringLiteral("12345"));
    p.key(Qt::Key_Return); // too short for a card PIN: the prompt stays
    QCOMPARE(p.answer(), QStringLiteral("none"));
    QVERIFY(p.text().contains(QStringLiteral("The card's PIN has 6 to 8 characters.")));
    p.typed(QStringLiteral("6"));
    p.key(Qt::Key_Return); // the PIN typed and Enter: allow once
    QCOMPARE(p.answer(), QStringLiteral("yes 123456"));
    p.show(sshPrompt(true, false));
    p.typed(QStringLiteral("123456"));
    p.key(Qt::Key_Escape); // a no carries no PIN
    QCOMPARE(p.answer(), QStringLiteral("no "));
}

// B.Secret's single sign-on: "Always for this program" only when the core offers it, as a fourth choice after
// Deny; the confirmation to turn it on starts on Cancel.
void tst_secretprompt::singleSignOnPrompts()
{
    Prompted p;
    p.show(proto::ConsentPrompt{ "/usr/bin/balsa", "mail", 4, false });
    QCOMPARE(p.view.findChildren<QPushButton *>().size(), 3);
    const proto::ConsentPrompt always{ "/usr/bin/balsa", "mail", 4, true };
    p.show(always);
    QCOMPARE(buttonTexts(p.view).size(), 4);
    QCOMPARE(buttonTexts(p.view).last(), QStringLiteral("Always for this program"));
    p.key(Qt::Key_Return); // starts on Deny
    QCOMPARE(p.answer(), QStringLiteral("no"));
    p.show(always);
    for (int i = 0; i < 3; ++i)
        p.key(Qt::Key_Tab);
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("always"));

    const proto::ConfirmSsoPrompt on{ "/usr/bin/bsecret" };
    p.show(on);
    QVERIFY(p.text().contains(QStringLiteral("/usr/bin/bsecret")));
    QVERIFY(p.text().contains(QStringLiteral("single sign-on")));
    QCOMPARE(p.view.findChildren<QPushButton *>().size(), 2);
    p.key(Qt::Key_Return); // Enter alone: Cancel
    QCOMPARE(p.answer(), QStringLiteral("no"));
    p.show(on);
    p.key(Qt::Key_Tab);
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("yes"));
}

// The B.Secret manager's access (handoff 10): Enter alone denies.
void tst_secretprompt::managerAccessPrompt()
{
    Prompted p;
    const proto::ManagerAccessPrompt access{ "/usr/bin/bsecret-manager" };
    p.show(access);
    QVERIFY(p.text().contains(QStringLiteral("/usr/bin/bsecret-manager")));
    QVERIFY(p.text().contains(QStringLiteral("every program's secrets")));
    QCOMPARE(p.view.findChildren<QPushButton *>().size(), 2);
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("no"));
    p.show(access);
    p.key(Qt::Key_Tab);
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("yes"));
}

void tst_secretprompt::custodyPrompts()
{
    using enum proto::CustodyChange;
    Prompted p;
    // ConfirmCustody: the custodies after the change, the removed one, and what a new master key asks for.
    proto::ConfirmCustodyPrompt change{ "/usr/bin/bsecret-manager",
                                        true,
                                        { { Kept, 2, "work" }, { Kept, 5, "" }, { Removed, 4, "" } } };
    p.show(change);
    const QString text = p.text();
    QVERIFY(text.contains(QStringLiteral("/usr/bin/bsecret-manager")));
    QVERIFY(text.contains(QStringLiteral("the smart card “work”")));
    QVERIFY(text.contains(QStringLiteral("No longer: a passphrase.")));
    QVERIFY(text.contains(QStringLiteral("new master key")));
    QVERIFY(text.contains(QStringLiteral("your recovery key, typed again, or a new one")));
    QVERIFY(!text.contains(QStringLiteral("TPM PIN")));
    p.key(Qt::Key_Return); // Enter alone: Cancel
    QCOMPARE(p.answer(), QStringLiteral("no"));
    p.show(change);
    p.key(Qt::Key_Tab);
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("yes"));
    // An addition only: no new master key, nothing about it.
    change.rotate = false;
    change.lines.back().change = Added;
    p.show(change);
    QVERIFY(p.text().contains(QStringLiteral("a passphrase (new)")));
    QVERIFY(!p.text().contains(QStringLiteral("master key")));

    // RecoveryChoice: the key typed and Enter keeps it; "New key" answers empty; Escape cancels; again says so.
    p.show(proto::RecoveryChoicePrompt{ false });
    QVERIFY(!p.text().contains(QStringLiteral("not your recovery key")));
    p.key(Qt::Key_Return); // nothing typed: nothing happens
    QCOMPARE(p.answer(), QStringLiteral("none"));
    p.typed(QStringLiteral("abcd-efgh"));
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("yes abcd-efgh"));
    p.show(proto::RecoveryChoicePrompt{ true });
    QVERIFY(p.text().contains(QStringLiteral("That is not your recovery key.")));
    p.view.findChildren<QPushButton *>().at(int(buttonTexts(p.view).indexOf(QStringLiteral("New key"))))->click();
    QCOMPARE(p.answer(), QStringLiteral("yes "));
    p.show(proto::RecoveryChoicePrompt{ true });
    p.key(Qt::Key_Escape);
    QCOMPARE(p.answer(), QStringLiteral("no"));
}

void tst_secretprompt::cardSecretPrompt()
{
    using enum proto::CardAction;
    using What = proto::CardSecret;
    Prompted p;
    // The current PIN: the operation named, the tries shown; Enter alone, or a PIN of the wrong length, sends nothing.
    proto::CardSecretPrompt card{ "/usr/bin/bsecret-manager", ChangePin, What::Pin, 5 };
    p.show(card);
    QString text = p.text();
    QVERIFY(text.contains(QStringLiteral("Change your card's PIN")));
    QVERIFY(text.contains(QStringLiteral("/usr/bin/bsecret-manager asks to change your smart card's PIN.")));
    QVERIFY(text.contains(QStringLiteral("Type its current PIN. 5 tries left.")));
    p.key(Qt::Key_Return);
    p.typed(QStringLiteral("12345"));
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("none"));
    QVERIFY(p.text().contains(QStringLiteral("It has 6 to 8 characters.")));
    p.typed(QStringLiteral("123456"));
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("yes 123456"));
    p.show(card);
    p.key(Qt::Key_Escape);
    QCOMPARE(p.answer(), QStringLiteral("no"));
    card.tries = 1;
    p.show(card);
    QVERIFY(p.text().contains(QStringLiteral("One try is left before the card locks.")));

    // The new PIN: asked twice, digits only; Enter in the first field moves to the second.
    card.what = What::NewPin;
    card.tries = -1;
    p.show(card);
    QVERIFY(p.text().contains(QStringLiteral("Choose the new PIN: 6 to 8 digits.")));
    p.typed(QStringLiteral("2468135"));
    p.key(Qt::Key_Return);
    p.typed(QStringLiteral("2468136"));
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("none"));
    QVERIFY(p.text().contains(QStringLiteral("The two entries differ.")));
    p.show(card);
    p.typed(QStringLiteral("abcdef"));
    p.key(Qt::Key_Return);
    p.typed(QStringLiteral("abcdef"));
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("none"));
    QVERIFY(p.text().contains(QStringLiteral("Use 6 to 8 digits.")));
    p.typed(QStringLiteral("24681357")); // both fields were emptied, the first has the focus
    p.key(Qt::Key_Return);
    p.typed(QStringLiteral("24681357"));
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("yes 24681357"));

    // Unblock: the PUK with its tries (the last one's warning), then the new PIN under "Unblock".
    p.show(proto::CardSecretPrompt{ "/usr/bin/bsecret-manager", UnblockPin, What::Puk, 1 });
    text = p.text();
    QVERIFY(text.contains(QStringLiteral("unblock your smart card's PIN with its PUK")));
    QVERIFY(text.contains(QStringLiteral("after a wrong one the card's keys can only be erased")));
    QVERIFY(buttonTexts(p.view).contains(QStringLiteral("Next")));
    p.show(proto::CardSecretPrompt{ "/usr/bin/bsecret-manager", UnblockPin, What::NewPin });
    QVERIFY(buttonTexts(p.view).contains(QStringLiteral("Unblock")));

    // The management key for a new key in slot 84: its length by the card's algorithm, hexadecimal only.
    p.show(proto::CardSecretPrompt{ "/usr/bin/bsecret-manager", Generate, What::ManagementKey, -1, 0x84, 0x03 });
    text = p.text();
    QVERIFY(text.contains(QStringLiteral("generate a new P-384 key in your smart card's slot 84")));
    QVERIFY(text.contains(QStringLiteral("48 hexadecimal digits (3DES)")));
    QVERIFY(buttonTexts(p.view).contains(QStringLiteral("Generate")));
    p.typed(QStringLiteral("0102030405060708"));
    p.key(Qt::Key_Return);
    QVERIFY(p.text().contains(QStringLiteral("Type 48 hexadecimal digits")));
    const QString factory = QStringLiteral("010203040506070801020304050607080102030405060708");
    p.typed(QString(factory).replace(0, 1, QStringLiteral("g")));
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("none"));
    p.typed(factory);
    p.key(Qt::Key_Return);
    QCOMPARE(p.answer(), QStringLiteral("yes ") + factory);
    p.show(proto::CardSecretPrompt{ "/usr/bin/bsecret-manager", Generate, What::ManagementKey, -1, 0x84, 0x0C });
    QVERIFY(p.text().contains(QStringLiteral("64 hexadecimal digits (AES-256)")));
}

void tst_secretprompt::sessionSshEnvironment()
{
    bqs::shell::Session session(QStringLiteral("wayland-bqs-ssh-env-test"));
    session.setSshEnvironment(QStringLiteral("/run/user/1000/bsecret/ssh-agent"),
                              QStringLiteral("/usr/bin/bsecret-askpass"));
    const QProcessEnvironment env = session.environment();
    QCOMPARE(env.value(QStringLiteral("SSH_AUTH_SOCK")), QStringLiteral("/run/user/1000/bsecret/ssh-agent"));
    QCOMPARE(env.value(QStringLiteral("SSH_ASKPASS")), QStringLiteral("/usr/bin/bsecret-askpass"));
    QCOMPARE(env.value(QStringLiteral("SSH_ASKPASS_REQUIRE")), QStringLiteral("prefer"));
    QVERIFY(!env.contains(QStringLiteral("BSECRET_SSH_AGENT"))); // the core's, not the clients'
}

void tst_secretprompt::shellHidesMarkForScreenshot()
{
    bqs::deco::Decoration decoration(QApplication::font());
    bqs::wm::WindowManager manager(&decoration);
    manager.setOutputSize(QSize(800, 600));
    Shell shell(&manager, QStringLiteral("wayland-bqs-secret-mark-test"));
    shell.setOutputSize(QSize(800, 600));
    shell.setOutputGeometry(QRect(0, 0, 800, 600));
    QVERIFY(!shell.secretMarkApplet()); // no B.Secret yet: no mark
    FakeCore core;
    Channel *channel = pairedChannel(core, nullptr);
    QVERIFY(channel);
    shell.attachSecretChannel(channel);
    auto *mark = shell.secretMarkApplet();
    QVERIFY(mark);
    QVERIFY(!mark->isMarkHidden());
    shell.setSecretMarkHidden(true);
    QVERIFY(mark->isMarkHidden());
    shell.setSecretMarkHidden(false);
    QVERIFY(!mark->isMarkHidden());
}

void tst_secretprompt::realCoreEndToEnd()
{
    // The real bsecret-core started by B.Secret's library, the real bsecret client asking it to enrol,
    // and the prompts answered in B.QS's view. Software custodies only: never the
    // machine's card or TPM.
    QTemporaryDir root;
    QVERIFY(QDir(root.path()).mkpath(QStringLiteral("run")));
    QFile::setPermissions(root.filePath(QStringLiteral("run")), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QProcessEnvironment environment;
    environment.insert(QStringLiteral("HOME"), root.path());
    environment.insert(QStringLiteral("XDG_RUNTIME_DIR"), root.filePath(QStringLiteral("run")));
    environment.insert(QStringLiteral("XDG_DATA_HOME"), root.filePath(QStringLiteral("data")));

    // The core's audit lines to stderr, not to the journal of whoever runs this; the channel would drop the variable.
    const QString wrapper = root.filePath(QStringLiteral("core"));
    QFile script(wrapper);
    QVERIFY(script.open(QIODevice::WriteOnly));
    script.write("#!/bin/sh\nBSECRET_AUDIT=stderr exec " BQS_TEST_BSECRET_CORE "\n");
    script.close();
    QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));

    Channel channel(wrapper, environment);
    SecretPromptView view;
    view.setInputGuard({});
    QString recoveryKey;
    QList<uint16_t> seen;
    connect(&view, &SecretPromptView::answered, &channel, &Channel::answer);
    connect(&channel, &Channel::prompted, this, [&](const session::Prompt &p) {
        seen.append(p.type);
        if (!p.secret.isEmpty())
            recoveryKey = p.secret;
        view.showPrompt(p);
        for (qsizetype i = 0; i < p.fields.size(); ++i) {
            type(view, QStringLiteral("a long passphrase"));
            press(view, Qt::Key_Return);
        }
        if (p.fields.isEmpty()) {
            press(view, Qt::Key_Tab);
            press(view, Qt::Key_Return);
        }
    });
    channel.start();
    const QString socket = root.filePath(QStringLiteral("run/bsecret/socket"));
    QTRY_VERIFY(QFile::exists(socket));

    auto client = [&](const QStringList &arguments) {
        QProcess process;
        QProcessEnvironment env;
        env.insert(QStringLiteral("XDG_RUNTIME_DIR"), root.filePath(QStringLiteral("run")));
        process.setProcessEnvironment(env);
        process.start(QStringLiteral(BQS_TEST_BSECRET_CLI), arguments);
        // Not waitForFinished(): the prompts reach this process through its event loop.
        QElapsedTimer waited;
        waited.start();
        while (process.state() != QProcess::NotRunning && waited.elapsed() < 60'000)
            QTest::qWait(20);
        if (process.state() != QProcess::NotRunning)
            return std::pair(-1, QByteArray());
        return std::pair(process.exitCode(), process.readAllStandardOutput() + process.readAllStandardError());
    };
    auto [status, out] =
            client({ QStringLiteral("enrol"), QStringLiteral("--recovery"), QStringLiteral("--passphrase") });
    QCOMPARE(status, 0);
    QCOMPARE(seen, (QList<uint16_t>{ proto::kConfirmEnrolPrompt, proto::kShowSecretPrompt, proto::kNewSecretPrompt }));
    QCOMPARE(recoveryKey.size(), 32);
    QTRY_VERIFY(!channel.isLocked());
    std::tie(status, out) = client({ QStringLiteral("status") });
    QCOMPARE(out, QByteArray("unlocked\ncustodies: recovery passphrase\nsingle sign-on: off\n"));

    // Single sign-on on: the real core asks B.QS to confirm (answered yes above); off asks nothing.
    seen.clear();
    std::tie(status, out) = client({ QStringLiteral("sso"), QStringLiteral("on") });
    QCOMPARE(status, 0);
    QCOMPARE(seen, QList<uint16_t>{ proto::kConfirmSsoPrompt });
    std::tie(status, out) = client({ QStringLiteral("status") });
    QVERIFY(out.endsWith("single sign-on: on\n"));
    std::tie(status, out) = client({ QStringLiteral("sso"), QStringLiteral("off") });
    QCOMPARE(status, 0);
    QCOMPARE(seen.size(), 1);
    std::tie(status, out) = client({ QStringLiteral("status") });
    QVERIFY(out.endsWith("single sign-on: off\n"));
}

QTEST_MAIN(tst_secretprompt)
#include "tst_secretprompt.moc"
