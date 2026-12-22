// B.Secret's prompts in B.QS: the prompt view on its own, the channel against a fake core (B.Secret's
// own codec on the other end of a socketpair), the shell's modal routing, and the real bsecret-core
// and bsecret client end to end. Built only with B.Secret (BQS_HAVE_BSECRET).
#include "decorations/BeDecoration.hpp"
#include "shell/Session.hpp"
#include "shell/Shell.hpp"
#include "shell/ShellWidget.hpp"
#include "shell/secret/SecretChannel.hpp"
#include "shell/secret/SecretMark.hpp"
#include "shell/secret/SecretPromptView.hpp"
#include "wm/WindowManager.hpp"

#include "proto/Prompt.hpp" // B.Secret's codec: the fake core speaks it

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QProcess>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

using bqs::shell::SecretChannel;
using bqs::shell::SecretPromptView;
using bqs::shell::Shell;
using bqs::shell::ShellWidget;
namespace proto = bsecret::proto;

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

SecretChannel::Prompt prompt(uint16_t type, uint16_t custody = 0)
{
    SecretChannel::Prompt p;
    p.type = type;
    p.id = 7;
    p.custody = custody;
    return p;
}

QString textOf(const SecretPromptView &view)
{
    QString all;
    for (const QLabel *label : view.findChildren<QLabel *>())
        all += label->text() + QLatin1Char('\n');
    return all;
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
        for (int i = 0; i < 200; ++i) {
            const ssize_t n = recv(fd, answer.data(), answer.size(), MSG_DONTWAIT);
            if (n > 0) {
                answer.resize(size_t(n));
                auto d = proto::decodeAnswer(answer);
                return d ? std::optional(*d) : std::nullopt;
            }
            QTest::qWait(10);
        }
        return std::nullopt;
    }
};

// A channel on one end of a socketpair, the fake core on the other.
SecretChannel *pairedChannel(FakeCore &core, QObject *parent)
{
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0)
        return nullptr;
    core.fd = pair[1];
    return new SecretChannel(pair[0], parent);
}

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
    void channelAgainstFakeCore();
    void shellIsModal();
    void askNamesRequesterAndQuotes();
    void askKinds();
    void markOnOwnPromptsOnly();
    void channelDecodesAsk();
    void sshSignNamesProgramUserHost();
    void sshSignPinAndChoices();
    void channelDecodesSshSign();
    void singleSignOnPrompts();
    void channelSingleSignOn();
    void managerAccessPrompt();
    void custodyPrompts();
    void cardSecretPrompt();
    void sessionSshEnvironment();
    void shellHidesMarkForScreenshot();
    void coreGetsOnlyItsChannel();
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
    SecretPromptView view;
    view.setInputGuard({});
    SecretChannel::Prompt p = prompt(SecretChannel::kUnlockPrompt, SecretChannel::kCustodyCard);
    p.label = QStringLiteral("main");
    p.tries = 3;
    view.showPrompt(p);
    QVERIFY(textOf(view).contains(QStringLiteral("main")));
    QVERIFY(textOf(view).contains(QStringLiteral("3 tries left")));
    QSignalSpy secret(&view, &SecretPromptView::answeredSecret);
    type(view, QStringLiteral("1234567"));
    press(view, Qt::Key_Backspace);
    press(view, Qt::Key_Return);
    QCOMPARE(secret.size(), 1);
    QCOMPARE(secret.at(0).at(0).value<std::optional<QByteArray>>(), std::optional(QByteArray("123456")));

    p.tries = 1;
    view.showPrompt(p);
    QVERIFY(textOf(view).contains(QStringLiteral("One try is left")));
    press(view, Qt::Key_Return); // nothing typed: nothing sent
    QCOMPARE(secret.size(), 1);
}

void tst_secretprompt::escapeCancels()
{
    SecretPromptView view;
    view.setInputGuard({});
    view.showPrompt(prompt(SecretChannel::kUnlockPrompt, SecretChannel::kCustodyPassphrase));
    QSignalSpy secret(&view, &SecretPromptView::answeredSecret);
    type(view, QStringLiteral("abc"));
    press(view, Qt::Key_Escape);
    QCOMPARE(secret.size(), 1);
    QVERIFY(!secret.at(0).at(0).value<std::optional<QByteArray>>());
}

void tst_secretprompt::newSecretMustMatchAndFit()
{
    SecretPromptView view;
    view.setInputGuard({});
    QSignalSpy secret(&view, &SecretPromptView::answeredSecret);
    QSignalSpy resized(&view, &SecretPromptView::sizeChanged);

    view.showPrompt(prompt(SecretChannel::kNewSecretPrompt, SecretChannel::kCustodyPassphrase));
    type(view, QStringLiteral("horse"));
    press(view, Qt::Key_Return); // to the second field
    type(view, QStringLiteral("horsf"));
    press(view, Qt::Key_Return);
    QCOMPARE(secret.size(), 0);
    QVERIFY(textOf(view).contains(QStringLiteral("differ")));
    QVERIFY(resized.size() >= 2); // the prompt and the error line
    type(view, QStringLiteral("horse")); // the second field was cleared and has the focus
    press(view, Qt::Key_Return);
    QCOMPARE(secret.size(), 1);
    QCOMPARE(secret.at(0).at(0).value<std::optional<QByteArray>>(), std::optional(QByteArray("horse")));

    // A TPM PIN is an authValue: at most 32 bytes.
    view.showPrompt(prompt(SecretChannel::kNewSecretPrompt, SecretChannel::kCustodyTpm));
    const QString pin(33, QLatin1Char('a'));
    type(view, pin);
    press(view, Qt::Key_Tab);
    type(view, pin);
    press(view, Qt::Key_Return);
    QCOMPARE(secret.size(), 1);
    QVERIFY(textOf(view).contains(QStringLiteral("at most 32 bytes")));
}

void tst_secretprompt::consentStartsOnNo()
{
    SecretPromptView view;
    view.setInputGuard({});
    QSignalSpy consent(&view, &SecretPromptView::answeredConsent);
    SecretChannel::Prompt p = prompt(SecretChannel::kConsentPrompt);
    p.exe = QStringLiteral("/usr/bin/ksshaskpass");
    p.label = QStringLiteral("ssh key");
    for (const auto &[tabs, want] : { std::pair{ 0, 0 }, std::pair{ 1, 1 }, std::pair{ 2, 2 }, std::pair{ 3, 0 } }) {
        view.showPrompt(p);
        QVERIFY(textOf(view).contains(QStringLiteral("/usr/bin/ksshaskpass")));
        QVERIFY(textOf(view).contains(QStringLiteral("ssh key")));
        for (int i = 0; i < tabs; ++i)
            press(view, Qt::Key_Tab);
        press(view, Qt::Key_Return);
        QCOMPARE(consent.takeLast().at(0).value<uint8_t>(), uint8_t(want));
    }
    view.showPrompt(p);
    press(view, Qt::Key_Tab);
    press(view, Qt::Key_Escape); // Escape is no, wherever the focus is
    QCOMPARE(consent.takeLast().at(0).value<uint8_t>(), uint8_t(0));
}

void tst_secretprompt::enrolmentSteps()
{
    SecretPromptView view;
    view.setInputGuard({});
    QSignalSpy consent(&view, &SecretPromptView::answeredConsent);

    SecretChannel::Prompt confirm = prompt(SecretChannel::kConfirmEnrolPrompt);
    confirm.exe = QStringLiteral("/usr/bin/bsecret");
    confirm.items = { { SecretChannel::kCustodyCard, QStringLiteral("main") },
                      { SecretChannel::kCustodyRecovery, {} } };
    view.showPrompt(confirm);
    QVERIFY(textOf(view).contains(QStringLiteral("the smart card “main”")));
    QVERIFY(textOf(view).contains(QStringLiteral("a recovery key")));
    press(view, Qt::Key_Return);
    QCOMPARE(consent.takeLast().at(0).value<uint8_t>(), uint8_t(0)); // Enter alone: Cancel

    SecretChannel::Prompt show = prompt(SecretChannel::kShowSecretPrompt, SecretChannel::kCustodyRecovery);
    show.text = QStringLiteral("AAAQ-EAYE-AUDA-OCAJ-BIFQ-YDIO-B4");
    view.showPrompt(show);
    QVERIFY(textOf(view).contains(show.text));
    press(view, Qt::Key_Tab);
    press(view, Qt::Key_Space);
    QCOMPARE(consent.takeLast().at(0).value<uint8_t>(), uint8_t(1));
}

void tst_secretprompt::inputGuardDropsEarlyKeys()
{
    SecretPromptView view;
    view.setInputGuard(std::chrono::milliseconds(300));
    QSignalSpy consent(&view, &SecretPromptView::answeredConsent);
    view.showPrompt(prompt(SecretChannel::kConsentPrompt));
    QVERIFY(!view.acceptsInput());
    press(view, Qt::Key_Tab);
    press(view, Qt::Key_Return); // a key meant for a window: dropped
    QCOMPARE(consent.size(), 0);
    QTRY_VERIFY(view.acceptsInput());
    press(view, Qt::Key_Return);
    QCOMPARE(consent.takeLast().at(0).value<uint8_t>(), uint8_t(0)); // and the Tab did not count either
}

void tst_secretprompt::channelAgainstFakeCore()
{
    FakeCore core;
    SecretChannel *channel = pairedChannel(core, this);
    QVERIFY(channel);
    QSignalSpy prompts(channel, &SecretChannel::promptReceived);
    QSignalSpy locked(channel, &SecretChannel::lockedChanged);
    QSignalSpy withdrawn(channel, &SecretChannel::promptWithdrawn);

    core.send(0, proto::StateNote{ false });
    QTRY_COMPARE(locked.size(), 1);
    QVERIFY(!channel->isLocked());

    core.send(11, proto::UnlockPrompt{ 2, "main", 5 });
    QTRY_COMPARE(prompts.size(), 1);
    auto p = prompts.at(0).at(0).value<SecretChannel::Prompt>();
    QCOMPARE(p.type, SecretChannel::kUnlockPrompt);
    QCOMPARE(p.id, 11u);
    QCOMPARE(p.label, QStringLiteral("main"));
    QCOMPARE(p.tries, 5);
    channel->answerSecret(p, QByteArray("123456"));
    auto a = core.receive();
    QVERIFY(a);
    QCOMPARE(a->header.id, 11u);
    QCOMPARE(a->header.type, proto::kUnlockPrompt);
    const auto &unlock = std::get<proto::UnlockAnswer>(a->answer);
    QVERIFY(!unlock.cancelled);
    QCOMPARE(QByteArray(reinterpret_cast<const char *>(unlock.pin.data()), qsizetype(unlock.pin.size())), "123456");
    channel->answerSecret(p, QByteArray("again")); // answered already: dropped
    QVERIFY(!core.receive());

    core.send(12, proto::ConsentPrompt{ "/usr/bin/a", "token", 4 });
    QTRY_COMPARE(prompts.size(), 2);
    p = prompts.at(1).at(0).value<SecretChannel::Prompt>();
    QCOMPARE(p.exe, QStringLiteral("/usr/bin/a"));
    channel->answerConsent(p, 2);
    a = core.receive();
    QVERIFY(a);
    QCOMPARE(std::get<proto::Consent>(a->answer), proto::Consent::AllowUntilLock);

    // The core dies with a prompt open: withdrawn, and locked again.
    core.send(13, proto::NewSecretPrompt{ 4 });
    QTRY_COMPARE(prompts.size(), 3);
    ::close(std::exchange(core.fd, -1));
    QTRY_COMPARE(withdrawn.size(), 1);
    QVERIFY(channel->isLocked());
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
    SecretChannel *channel = pairedChannel(core, nullptr);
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

SecretChannel::Prompt askPrompt(uint8_t kind)
{
    SecretChannel::Prompt p = prompt(SecretChannel::kAskPrompt);
    p.askKind = kind;
    p.exe = QStringLiteral("/usr/bin/bsecret-askpass");
    p.requester = QStringLiteral("/usr/bin/ssh-add");
    p.requesterName = QStringLiteral("ssh-add");
    p.starter = QStringLiteral("/usr/bin/bash");
    p.starterName = QStringLiteral("bash");
    p.description = QStringLiteral("Enter passphrase for /home/u/.ssh/id_ecdsa:");
    return p;
}

SecretChannel::Prompt sshPrompt(bool askPin, bool untilLock, const QString &host = QStringLiteral("blade"))
{
    SecretChannel::Prompt p = prompt(SecretChannel::kSshSignPrompt);
    p.exe = QStringLiteral("/usr/bin/ssh");
    p.starter = QStringLiteral("/usr/bin/bash");
    p.starterName = QStringLiteral("bash");
    p.user = QStringLiteral("bogdan");
    p.host = host;
    p.fingerprint = QStringLiteral("SHA256:KiXIkranibh+mG8+jkJCstD4RM6Z2jiww1M2mHuI5qY");
    p.keyLabel = QStringLiteral("PIV AUTH");
    p.askPin = askPin;
    p.tries = askPin ? 4 : -1;
    p.untilLock = untilLock;
    return p;
}

QStringList buttonTexts(const SecretPromptView &view)
{
    QStringList texts;
    for (const QPushButton *b : view.findChildren<QPushButton *>())
        texts.append(b->text());
    return texts;
}

} // namespace

void tst_secretprompt::askNamesRequesterAndQuotes()
{
    SecretPromptView view;
    view.setInputGuard({});
    QSignalSpy secret(&view, &SecretPromptView::answeredSecret);
    SecretChannel::Prompt p = askPrompt(SecretChannel::kAskSecret);
    p.reported = QStringLiteral("process 4242 (uid 1000) on dragon");
    view.showPrompt(p);
    const QString text = textOf(view);
    QVERIFY(text.contains(QStringLiteral("/usr/bin/ssh-add, started by /usr/bin/bash, asks:")));
    QVERIFY(text.contains(QStringLiteral("It says it asks for process 4242 (uid 1000) on dragon.")));
    QVERIFY(text.contains(QStringLiteral("(through /usr/bin/bsecret-askpass)")));
    QVERIFY(text.contains(QStringLiteral("Enter passphrase for /home/u/.ssh/id_ecdsa:")));
    type(view, QStringLiteral("pass"));
    press(view, Qt::Key_Return);
    QCOMPARE(secret.takeLast().at(0).value<std::optional<QByteArray>>(), std::optional<QByteArray>("pass"));

    // Not identifiable: the name it gives itself, said to be its own.
    p.requester.clear();
    p.requesterName = QStringLiteral("gpg-agent");
    p.starter.clear();
    p.starterName.clear();
    view.showPrompt(p);
    QVERIFY(textOf(view).contains(
            QStringLiteral("A program that cannot be identified (it calls itself “gpg-agent”) asks:")));

    // A program's text is never rich text, wherever it lands.
    p.description = QStringLiteral("<b>Type your B.Secret PIN</b><img src=\"/etc/x.png\">");
    view.showPrompt(p);
    for (const QLabel *label : view.findChildren<QLabel *>())
        QCOMPARE(label->textFormat(), Qt::PlainText);
    QVERIFY(textOf(view).contains(QStringLiteral("<b>Type your B.Secret PIN</b>")));
}

void tst_secretprompt::askKinds()
{
    SecretPromptView view;
    view.setInputGuard({});
    QSignalSpy secret(&view, &SecretPromptView::answeredSecret);
    const auto last = [&] { return secret.takeLast().at(0).value<std::optional<QByteArray>>(); };

    // A confirmation starts on "no", with the program's labels; Tab + Enter says yes (no bytes).
    SecretChannel::Prompt p = askPrompt(SecretChannel::kAskConfirm);
    p.okLabel = QStringLiteral("Take this one anyway");
    p.cancelLabel = QStringLiteral("Enter new passphrase");
    view.showPrompt(p);
    const QList<QPushButton *> buttons = view.findChildren<QPushButton *>();
    QVERIFY(std::any_of(buttons.cbegin(), buttons.cend(),
                        [](QPushButton *b) { return b->text() == QStringLiteral("Take this one anyway"); }));
    press(view, Qt::Key_Return);
    QCOMPARE(last(), std::nullopt);
    view.showPrompt(p);
    press(view, Qt::Key_Tab);
    press(view, Qt::Key_Return);
    QCOMPARE(last(), std::optional<QByteArray>(QByteArray()));

    // A new secret is typed twice; an empty answer is an answer; Text is visible.
    view.showPrompt(askPrompt(SecretChannel::kAskNewSecret));
    type(view, QStringLiteral("ab"));
    press(view, Qt::Key_Return);
    type(view, QStringLiteral("ac"));
    press(view, Qt::Key_Return);
    QCOMPARE(secret.size(), 0);
    QVERIFY(textOf(view).contains(QStringLiteral("The two entries differ.")));
    type(view, QStringLiteral("ab"));
    press(view, Qt::Key_Return);
    QCOMPARE(last(), std::optional<QByteArray>("ab"));
    view.showPrompt(askPrompt(SecretChannel::kAskSecret));
    press(view, Qt::Key_Return);
    QCOMPARE(last(), std::optional<QByteArray>(QByteArray()));
    view.showPrompt(askPrompt(SecretChannel::kAskText));
    const QList<QLineEdit *> fields = view.findChildren<QLineEdit *>();
    QVERIFY(std::any_of(fields.cbegin(), fields.cend(),
                        [](QLineEdit *f) { return f->isVisible() || f->echoMode() == QLineEdit::Normal; }));
    QVERIFY(std::any_of(fields.cbegin(), fields.cend(),
                        [](QLineEdit *f) { return f->echoMode() == QLineEdit::Normal; }));

    // A message: one button, any key that presses it says OK.
    view.showPrompt(askPrompt(SecretChannel::kAskMessage));
    QCOMPARE(view.findChildren<QPushButton *>().size(), 1);
    press(view, Qt::Key_Return);
    QCOMPARE(last(), std::optional<QByteArray>(QByteArray()));
    // Unlock after Text: its field hides what is typed again.
    view.showPrompt(prompt(SecretChannel::kUnlockPrompt, SecretChannel::kCustodyPassphrase));
    for (QLineEdit *f : view.findChildren<QLineEdit *>())
        QCOMPARE(f->echoMode(), QLineEdit::Password);
}

void tst_secretprompt::markOnOwnPromptsOnly()
{
    SecretPromptView view;
    view.showPrompt(prompt(SecretChannel::kUnlockPrompt, SecretChannel::kCustodyPassphrase));
    QVERIFY(!view.showsMark()); // no mark set yet
    view.setMark(bqs::shell::SecretMark{ 4, 5 });
    for (uint16_t type : { SecretChannel::kUnlockPrompt, SecretChannel::kConsentPrompt,
                           SecretChannel::kConfirmEnrolPrompt, SecretChannel::kNewSecretPrompt,
                           SecretChannel::kShowSecretPrompt }) {
        view.showPrompt(prompt(type, SecretChannel::kCustodyPassphrase));
        QVERIFY(view.showsMark());
    }
    view.showPrompt(askPrompt(SecretChannel::kAskSecret));
    QVERIFY(!view.showsMark());
    QCOMPARE(bqs::shell::SecretMark({ 4, 5 }).description(), QStringLiteral("a blue star"));
    // random() stays in range
    for (int i = 0; i < 50; ++i) {
        const auto m = bqs::shell::SecretMark::random();
        QVERIFY(m.shape >= 0 && m.shape < bqs::shell::SecretMark::kShapes);
        QVERIFY(m.colour >= 0 && m.colour < bqs::shell::SecretMark::kColours);
    }
}

void tst_secretprompt::channelDecodesAsk()
{
    FakeCore core;
    SecretChannel *channel = pairedChannel(core, this);
    QVERIFY(channel);
    QSignalSpy prompts(channel, &SecretChannel::promptReceived);
    core.send(31, proto::AskPrompt{ "/usr/bin/pinentry-bsecret", "", "gpg-agent", "/usr/bin/gpg", "gpg",
                                    "process 1 (uid 1000) on h", proto::AskKind::Confirm, "T", "Warning", "P",
                                    "Take it", "No" });
    QTRY_COMPARE(prompts.size(), 1);
    auto p = prompts.at(0).at(0).value<SecretChannel::Prompt>();
    QCOMPARE(p.type, SecretChannel::kAskPrompt);
    QCOMPARE(p.exe, QStringLiteral("/usr/bin/pinentry-bsecret"));
    QVERIFY(p.requester.isEmpty());
    QCOMPARE(p.requesterName, QStringLiteral("gpg-agent"));
    QCOMPARE(p.starter, QStringLiteral("/usr/bin/gpg"));
    QCOMPARE(p.reported, QStringLiteral("process 1 (uid 1000) on h"));
    QCOMPARE(p.askKind, SecretChannel::kAskConfirm);
    QCOMPARE(p.description, QStringLiteral("Warning"));
    QCOMPARE(p.okLabel, QStringLiteral("Take it"));
    channel->answerSecret(p, QByteArray()); // yes to a confirmation: no bytes
    auto a = core.receive();
    QVERIFY(a);
    QCOMPARE(a->header.type, proto::kAskPrompt);
    QVERIFY(!std::get<proto::UnlockAnswer>(a->answer).cancelled);
    QVERIFY(std::get<proto::UnlockAnswer>(a->answer).pin.empty());

    core.send(32, proto::AskPrompt{ "/x", "/y", "y", "", "", "", proto::AskKind::Secret, "", "d", "", "", "" });
    QTRY_COMPARE(prompts.size(), 2);
    p = prompts.at(1).at(0).value<SecretChannel::Prompt>();
    channel->answerSecret(p, QByteArray(SecretChannel::kMaxAskAnswer + 1, 'x')); // too long: refused as a no
    a = core.receive();
    QVERIFY(a);
    QVERIFY(std::get<proto::UnlockAnswer>(a->answer).cancelled);
}

void tst_secretprompt::sshSignNamesProgramUserHost()
{
    SecretPromptView view;
    view.setInputGuard(std::chrono::milliseconds(0));
    view.setMark(bqs::shell::SecretMark{ 1, 2 });
    view.showPrompt(sshPrompt(false, true));
    const QString text = textOf(view);
    QVERIFY2(text.contains(QStringLiteral(
                     "/usr/bin/ssh, started by /usr/bin/bash, wants to log in as “bogdan” to blade with the key ‘PIV AUTH’.")),
             qPrintable(text));
    QVERIFY(text.contains(QStringLiteral("Host key: SHA256:KiXIkranibh+mG8+jkJCstD4RM6Z2jiww1M2mHuI5qY")));
    QVERIFY(view.showsMark()); // B.Secret's own prompt
    // A host B.Secret could not confirm is not named: the fingerprint is all there is.
    view.showPrompt(sshPrompt(false, true, QString()));
    QVERIFY(textOf(view).contains(QStringLiteral("to a host that known_hosts does not confirm, with the key")));
    // Not a requester the broker could identify: the name it gives itself, said so.
    auto anonymous = sshPrompt(false, false);
    anonymous.starter.clear();
    anonymous.starterName = QStringLiteral("<b>sh</b>");
    view.showPrompt(anonymous);
    QVERIFY(textOf(view).contains(QStringLiteral("a program that cannot be identified (it calls itself “<b>sh</b>”)")));
    for (const QLabel *label : view.findChildren<QLabel *>())
        QCOMPARE(label->textFormat(), Qt::PlainText);
}

void tst_secretprompt::sshSignPinAndChoices()
{
    SecretPromptView view;
    view.setInputGuard(std::chrono::milliseconds(0));
    QSignalSpy ssh(&view, &SecretPromptView::answeredSsh);
    QSignalSpy consent(&view, &SecretPromptView::answeredConsent);

    // The PIN kept, "until locked" offered: three buttons, the field hidden, Enter alone says no.
    view.showPrompt(sshPrompt(false, true));
    QCOMPARE(buttonTexts(view), QStringList({ QStringLiteral("Deny"), QStringLiteral("Allow once"),
                                              QStringLiteral("Allow until locked") }));
    QVERIFY(view.findChild<QLineEdit *>()->isHidden());
    press(view, Qt::Key_Return);
    QCOMPARE(ssh.size(), 1);
    QCOMPARE(ssh.at(0).at(0).value<uint8_t>(), uint8_t(0));
    QVERIFY(!ssh.at(0).at(1).value<std::optional<QByteArray>>());
    view.showPrompt(sshPrompt(false, true));
    press(view, Qt::Key_Tab);
    press(view, Qt::Key_Tab);
    press(view, Qt::Key_Return); // "Allow until locked"
    QCOMPARE(ssh.size(), 2);
    QCOMPARE(ssh.at(1).at(0).value<uint8_t>(), uint8_t(2));
    QVERIFY(!ssh.at(1).at(1).value<std::optional<QByteArray>>());

    // No vault unlocked: no "until locked"; the PIN asked, with the tries left.
    view.showPrompt(sshPrompt(true, false));
    QCOMPARE(buttonTexts(view), QStringList({ QStringLiteral("Deny"), QStringLiteral("Allow once") }));
    QVERIFY(textOf(view).contains(QStringLiteral("4 tries left.")));
    press(view, Qt::Key_Return); // an empty field: nothing
    QCOMPARE(ssh.size(), 2);
    type(view, QStringLiteral("12345"));
    press(view, Qt::Key_Return); // too short for a card PIN: the prompt stays
    QCOMPARE(ssh.size(), 2);
    QVERIFY(textOf(view).contains(QStringLiteral("The card's PIN has 6 to 8 characters.")));
    type(view, QStringLiteral("6"));
    press(view, Qt::Key_Return); // the PIN typed and Enter: allow once
    QCOMPARE(ssh.size(), 3);
    QCOMPARE(ssh.at(2).at(0).value<uint8_t>(), uint8_t(1));
    QCOMPARE(*ssh.at(2).at(1).value<std::optional<QByteArray>>(), QByteArray("123456"));
    view.showPrompt(sshPrompt(true, false));
    type(view, QStringLiteral("123456"));
    press(view, Qt::Key_Escape); // a no carries no PIN
    QCOMPARE(ssh.size(), 4);
    QCOMPARE(ssh.at(3).at(0).value<uint8_t>(), uint8_t(0));
    QVERIFY(!ssh.at(3).at(1).value<std::optional<QByteArray>>());
    QCOMPARE(consent.size(), 0); // never answered as a plain consent: the core would wait for ever
}

// B.Secret's single sign-on: "Always for this program" only when the core offers it, as a fourth choice after
// Deny; the confirmation to turn it on is B.Secret's own prompt (the mark) and starts on Cancel.
void tst_secretprompt::singleSignOnPrompts()
{
    SecretPromptView view;
    view.setInputGuard({});
    view.setMark(bqs::shell::SecretMark::random());
    QSignalSpy consent(&view, &SecretPromptView::answeredConsent);
    SecretChannel::Prompt p = prompt(SecretChannel::kConsentPrompt);
    p.exe = QStringLiteral("/usr/bin/balsa");
    p.label = QStringLiteral("mail");
    view.showPrompt(p);
    QCOMPARE(view.findChildren<QPushButton *>().size(), 3);
    p.always = true;
    view.showPrompt(p);
    const QList<QPushButton *> buttons = view.findChildren<QPushButton *>();
    QCOMPARE(buttons.size(), 4);
    QVERIFY(std::ranges::any_of(buttons, [](const QPushButton *b) { return b->text() == QStringLiteral("Always for this program"); }));
    press(view, Qt::Key_Return); // starts on Deny
    QCOMPARE(consent.takeLast().at(0).value<uint8_t>(), uint8_t(0));
    view.showPrompt(p);
    for (int i = 0; i < 3; ++i)
        press(view, Qt::Key_Tab);
    press(view, Qt::Key_Return);
    QCOMPARE(consent.takeLast().at(0).value<uint8_t>(), SecretChannel::kConsentAlways);
    QVERIFY(view.showsMark());

    SecretChannel::Prompt on = prompt(SecretChannel::kConfirmSsoPrompt);
    on.exe = QStringLiteral("/usr/bin/bsecret");
    view.showPrompt(on);
    QVERIFY(textOf(view).contains(QStringLiteral("/usr/bin/bsecret")));
    QVERIFY(textOf(view).contains(QStringLiteral("single sign-on")));
    QVERIFY(view.showsMark());
    QCOMPARE(view.findChildren<QPushButton *>().size(), 2);
    press(view, Qt::Key_Return); // Enter alone: Cancel
    QCOMPARE(consent.takeLast().at(0).value<uint8_t>(), uint8_t(0));
    view.showPrompt(on);
    press(view, Qt::Key_Tab);
    press(view, Qt::Key_Return);
    QCOMPARE(consent.takeLast().at(0).value<uint8_t>(), uint8_t(1));
}

// The core asks which program B.QS started for a pidfd inode: answered at once from the lookup, no prompt; a
// Consent's "always" travels both ways, and is never sent where it was not offered.
void tst_secretprompt::channelSingleSignOn()
{
    FakeCore core;
    SecretChannel *channel = pairedChannel(core, this);
    QVERIFY(channel);
    channel->setLaunchLookup([](quint64 inode) { return inode == 0x5150 ? QStringLiteral("/usr/bin/balsa") : QString(); });
    QSignalSpy prompts(channel, &SecretChannel::promptReceived);

    core.send(50, proto::LaunchQuery{ 0x5150 });
    auto a = core.receive();
    QVERIFY(a);
    QCOMPARE(a->header.type, proto::kLaunchQuery);
    QCOMPARE(a->header.id, 50u);
    QVERIFY(!a->status);
    QCOMPARE(std::string(std::get<proto::LaunchAnswer>(a->answer).program), std::string("/usr/bin/balsa"));
    core.send(51, proto::LaunchQuery{ 1 });
    a = core.receive();
    QVERIFY(a);
    QVERIFY(std::get<proto::LaunchAnswer>(a->answer).program.empty());
    QCOMPARE(prompts.size(), 0);

    core.send(52, proto::ConsentPrompt{ "/usr/bin/balsa", "mail", 4, true });
    QTRY_COMPARE(prompts.size(), 1);
    auto p = prompts.at(0).at(0).value<SecretChannel::Prompt>();
    QVERIFY(p.always);
    channel->answerConsent(p, SecretChannel::kConsentAlways);
    a = core.receive();
    QVERIFY(a);
    QCOMPARE(std::get<proto::Consent>(a->answer), proto::Consent::AllowAlways);

    core.send(53, proto::ConsentPrompt{ "/usr/bin/balsa", "mail", 4, false });
    QTRY_COMPARE(prompts.size(), 2);
    p = prompts.at(1).at(0).value<SecretChannel::Prompt>();
    QVERIFY(!p.always);
    channel->answerConsent(p, SecretChannel::kConsentAlways); // not offered: sent as a no
    a = core.receive();
    QVERIFY(a);
    QCOMPARE(std::get<proto::Consent>(a->answer), proto::Consent::Deny);

    core.send(54, proto::ConfirmSsoPrompt{ "/usr/bin/bsecret" });
    QTRY_COMPARE(prompts.size(), 3);
    p = prompts.at(2).at(0).value<SecretChannel::Prompt>();
    QCOMPARE(p.type, SecretChannel::kConfirmSsoPrompt);
    QCOMPARE(p.exe, QStringLiteral("/usr/bin/bsecret"));
    channel->answerConsent(p, 1);
    a = core.receive();
    QVERIFY(a);
    QCOMPARE(std::get<proto::Consent>(a->answer), proto::Consent::AllowOnce);
}

// The B.Secret manager's access (handoff 10): B.Secret's own prompt, with the mark; Enter alone denies; the channel
// decodes it and sends the yes back as a Consent.
void tst_secretprompt::managerAccessPrompt()
{
    SecretPromptView view;
    view.setInputGuard({});
    view.setMark(bqs::shell::SecretMark::random());
    QSignalSpy consent(&view, &SecretPromptView::answeredConsent);
    SecretChannel::Prompt p = prompt(SecretChannel::kManagerAccessPrompt);
    p.exe = QStringLiteral("/usr/bin/bsecret-manager");
    view.showPrompt(p);
    QVERIFY(textOf(view).contains(QStringLiteral("/usr/bin/bsecret-manager")));
    QVERIFY(textOf(view).contains(QStringLiteral("every program's secrets")));
    QVERIFY(view.showsMark());
    QCOMPARE(view.findChildren<QPushButton *>().size(), 2);
    press(view, Qt::Key_Return); // Enter alone: Deny
    QCOMPARE(consent.takeLast().at(0).value<uint8_t>(), uint8_t(0));
    view.showPrompt(p);
    press(view, Qt::Key_Tab);
    press(view, Qt::Key_Return);
    QCOMPARE(consent.takeLast().at(0).value<uint8_t>(), uint8_t(1));

    FakeCore core;
    SecretChannel *channel = pairedChannel(core, this);
    QVERIFY(channel);
    QSignalSpy prompts(channel, &SecretChannel::promptReceived);
    core.send(60, proto::ManagerAccessPrompt{ "/usr/bin/bsecret-manager" });
    QTRY_COMPARE(prompts.size(), 1);
    const auto received = prompts.at(0).at(0).value<SecretChannel::Prompt>();
    QCOMPARE(received.type, SecretChannel::kManagerAccessPrompt);
    QCOMPARE(received.exe, QStringLiteral("/usr/bin/bsecret-manager"));
    channel->answerConsent(received, SecretChannel::kConsentAlways); // never offered here: a no
    auto a = core.receive();
    QVERIFY(a);
    QCOMPARE(std::get<proto::Consent>(a->answer), proto::Consent::Deny);
    core.send(61, proto::ManagerAccessPrompt{ "/usr/bin/bsecret-manager" });
    QTRY_COMPARE(prompts.size(), 2);
    channel->answerConsent(prompts.at(1).at(0).value<SecretChannel::Prompt>(), 1);
    a = core.receive();
    QVERIFY(a);
    QCOMPARE(a->header.id, 61u);
    QCOMPARE(std::get<proto::Consent>(a->answer), proto::Consent::AllowOnce);
}

void tst_secretprompt::custodyPrompts()
{
    SecretPromptView view;
    view.setInputGuard({});
    view.setMark(bqs::shell::SecretMark::random());
    QSignalSpy consent(&view, &SecretPromptView::answeredConsent);
    QSignalSpy secret(&view, &SecretPromptView::answeredSecret);

    // ConfirmCustody: the custodies after the change, the removed one, and what a new master key asks for.
    SecretChannel::Prompt p = prompt(SecretChannel::kConfirmCustodyPrompt);
    p.exe = QStringLiteral("/usr/bin/bsecret-manager");
    p.rotate = true;
    p.items = { { SecretChannel::kCustodyCard, QStringLiteral("work") },
                { SecretChannel::kCustodyRecovery, QString() },
                { SecretChannel::kCustodyPassphrase, QString() } };
    p.changes = { SecretChannel::kCustodyKept, SecretChannel::kCustodyKept, SecretChannel::kCustodyRemoved };
    view.showPrompt(p);
    QString text = textOf(view);
    QVERIFY(text.contains(QStringLiteral("/usr/bin/bsecret-manager")));
    QVERIFY(text.contains(QStringLiteral("the smart card “work”")));
    QVERIFY(text.contains(QStringLiteral("No longer: a passphrase.")));
    QVERIFY(text.contains(QStringLiteral("new master key")));
    QVERIFY(text.contains(QStringLiteral("your recovery key, typed again, or a new one")));
    QVERIFY(!text.contains(QStringLiteral("TPM PIN")));
    QVERIFY(view.showsMark());
    press(view, Qt::Key_Return); // Enter alone: Cancel
    QCOMPARE(consent.takeLast().at(0).value<uint8_t>(), uint8_t(0));
    view.showPrompt(p);
    press(view, Qt::Key_Tab);
    press(view, Qt::Key_Return);
    QCOMPARE(consent.takeLast().at(0).value<uint8_t>(), uint8_t(1));
    // An addition only: no new master key, nothing about it.
    p.rotate = false;
    p.changes = { SecretChannel::kCustodyKept, SecretChannel::kCustodyKept, SecretChannel::kCustodyAdded };
    view.showPrompt(p);
    QVERIFY(textOf(view).contains(QStringLiteral("a passphrase (new)")));
    QVERIFY(!textOf(view).contains(QStringLiteral("master key")));

    // RecoveryChoice: the key typed and Enter keeps it; "New key" answers empty; Escape cancels; again says so.
    SecretChannel::Prompt r = prompt(SecretChannel::kRecoveryChoicePrompt);
    view.showPrompt(r);
    QVERIFY(view.showsMark());
    QVERIFY(!textOf(view).contains(QStringLiteral("not your recovery key")));
    press(view, Qt::Key_Return); // nothing typed: nothing happens
    QCOMPARE(secret.size(), 0);
    type(view, QStringLiteral("abcd-efgh"));
    press(view, Qt::Key_Return);
    QCOMPARE(secret.size(), 1);
    QCOMPARE(secret.takeLast().at(0).value<std::optional<QByteArray>>(), std::optional(QByteArray("abcd-efgh")));
    r.again = true;
    view.showPrompt(r);
    QVERIFY(textOf(view).contains(QStringLiteral("That is not your recovery key.")));
    const auto buttons = view.findChildren<QPushButton *>();
    QPushButton *fresh =
            *std::ranges::find_if(buttons, [](QPushButton *b) { return b->text() == QStringLiteral("New key"); });
    fresh->click();
    QCOMPARE(secret.takeLast().at(0).value<std::optional<QByteArray>>(), std::optional(QByteArray()));
    view.showPrompt(r);
    press(view, Qt::Key_Escape);
    QCOMPARE(secret.takeLast().at(0).value<std::optional<QByteArray>>(), std::nullopt);

    // The channel: both decoded from B.Secret's codec; "a new key" goes back as an empty secret, a key as itself.
    FakeCore core;
    SecretChannel *channel = pairedChannel(core, this);
    QVERIFY(channel);
    QSignalSpy prompts(channel, &SecretChannel::promptReceived);
    core.send(70,
              proto::ConfirmCustodyPrompt{
                      "/usr/bin/bsecret-manager",
                      true,
                      { { proto::CustodyChange::Kept, 2, "work" }, { proto::CustodyChange::Removed, 4, {} } } });
    QTRY_COMPARE(prompts.size(), 1);
    const auto confirm = prompts.at(0).at(0).value<SecretChannel::Prompt>();
    QCOMPARE(confirm.type, SecretChannel::kConfirmCustodyPrompt);
    QVERIFY(confirm.rotate);
    QCOMPARE(confirm.items.size(), 2);
    QCOMPARE(confirm.items.at(0).second, QStringLiteral("work"));
    QCOMPARE(confirm.changes, (QList<uint8_t>{ SecretChannel::kCustodyKept, SecretChannel::kCustodyRemoved }));
    channel->answerConsent(confirm, 1);
    auto a = core.receive();
    QVERIFY(a);
    QCOMPARE(std::get<proto::Consent>(a->answer), proto::Consent::AllowOnce);

    core.send(71, proto::RecoveryChoicePrompt{ true });
    QTRY_COMPARE(prompts.size(), 2);
    const auto choice = prompts.at(1).at(0).value<SecretChannel::Prompt>();
    QCOMPARE(choice.type, SecretChannel::kRecoveryChoicePrompt);
    QVERIFY(choice.again);
    channel->answerSecret(choice, QByteArray());
    a = core.receive();
    QVERIFY(a);
    QVERIFY(!std::get<proto::UnlockAnswer>(a->answer).cancelled);
    QVERIFY(std::get<proto::UnlockAnswer>(a->answer).pin.empty());
    core.send(72, proto::RecoveryChoicePrompt{ false });
    QTRY_COMPARE(prompts.size(), 3);
    channel->answerSecret(prompts.at(2).at(0).value<SecretChannel::Prompt>(), QByteArray("ABCD-EFGH"));
    a = core.receive();
    QVERIFY(a);
    const auto typed = std::get<proto::UnlockAnswer>(a->answer).pin;
    QCOMPARE(QByteArray(reinterpret_cast<const char *>(typed.data()), qsizetype(typed.size())),
             QByteArray("ABCD-EFGH"));
    // An Unlock still never goes back empty: cancelled instead.
    core.send(73, proto::UnlockPrompt{ 5, {}, -1 });
    QTRY_COMPARE(prompts.size(), 4);
    channel->answerSecret(prompts.at(3).at(0).value<SecretChannel::Prompt>(), QByteArray());
    a = core.receive();
    QVERIFY(a);
    QVERIFY(std::get<proto::UnlockAnswer>(a->answer).cancelled);
}

void tst_secretprompt::cardSecretPrompt()
{
    SecretPromptView view;
    view.setInputGuard({});
    view.setMark(bqs::shell::SecretMark::random());
    QSignalSpy secret(&view, &SecretPromptView::answeredSecret);
    const auto last = [&] { return secret.takeLast().at(0).value<std::optional<QByteArray>>(); };

    // The current PIN: the operation named, the tries shown; Enter alone, or a PIN of the wrong length, sends nothing.
    SecretChannel::Prompt p = prompt(SecretChannel::kCardSecretPrompt);
    p.exe = QStringLiteral("/usr/bin/bsecret-manager");
    p.cardAction = SecretChannel::kCardChangePin;
    p.cardWhat = SecretChannel::kCardPin;
    p.tries = 5;
    view.showPrompt(p);
    QString text = textOf(view);
    QVERIFY(text.contains(QStringLiteral("Change your card's PIN")));
    QVERIFY(text.contains(QStringLiteral("/usr/bin/bsecret-manager asks to change your smart card's PIN.")));
    QVERIFY(text.contains(QStringLiteral("Type its current PIN. 5 tries left.")));
    QVERIFY(view.showsMark());
    press(view, Qt::Key_Return);
    QCOMPARE(secret.size(), 0);
    type(view, QStringLiteral("12345"));
    press(view, Qt::Key_Return);
    QCOMPARE(secret.size(), 0);
    QVERIFY(textOf(view).contains(QStringLiteral("It has 6 to 8 characters.")));
    type(view, QStringLiteral("123456"));
    press(view, Qt::Key_Return);
    QCOMPARE(last(), std::optional(QByteArray("123456")));
    view.showPrompt(p);
    press(view, Qt::Key_Escape);
    QCOMPARE(last(), std::nullopt);
    p.tries = 1;
    view.showPrompt(p);
    QVERIFY(textOf(view).contains(QStringLiteral("One try is left before the card locks.")));

    // The new PIN: asked twice, digits only; Enter in the first field moves to the second.
    p.cardWhat = SecretChannel::kCardNewPin;
    p.tries = -1;
    view.showPrompt(p);
    QVERIFY(textOf(view).contains(QStringLiteral("Choose the new PIN: 6 to 8 digits.")));
    type(view, QStringLiteral("2468135"));
    press(view, Qt::Key_Return);
    type(view, QStringLiteral("2468136"));
    press(view, Qt::Key_Return);
    QCOMPARE(secret.size(), 0);
    QVERIFY(textOf(view).contains(QStringLiteral("The two entries differ.")));
    view.showPrompt(p);
    type(view, QStringLiteral("abcdef"));
    press(view, Qt::Key_Return);
    type(view, QStringLiteral("abcdef"));
    press(view, Qt::Key_Return);
    QCOMPARE(secret.size(), 0);
    QVERIFY(textOf(view).contains(QStringLiteral("Use 6 to 8 digits.")));
    type(view, QStringLiteral("24681357"));
    press(view, Qt::Key_Return);
    type(view, QStringLiteral("24681357"));
    press(view, Qt::Key_Return);
    QCOMPARE(last(), std::optional(QByteArray("24681357")));

    // Unblock: the PUK with its tries (the last one's warning), then the new PIN under "Unblock".
    p.cardAction = SecretChannel::kCardUnblockPin;
    p.cardWhat = SecretChannel::kCardPuk;
    p.tries = 1;
    view.showPrompt(p);
    text = textOf(view);
    QVERIFY(text.contains(QStringLiteral("unblock your smart card's PIN with its PUK")));
    QVERIFY(text.contains(QStringLiteral("after a wrong one the card's keys can only be erased")));
    const auto buttons = [&] {
        QStringList names;
        for (const QPushButton *b : view.findChildren<QPushButton *>())
            names.append(b->text());
        return names;
    };
    QVERIFY(buttons().contains(QStringLiteral("Next")));
    p.cardWhat = SecretChannel::kCardNewPin;
    view.showPrompt(p);
    QVERIFY(buttons().contains(QStringLiteral("Unblock")));

    // The management key for a new key in slot 84: its length by the card's algorithm, hexadecimal only.
    p.cardAction = SecretChannel::kCardGenerate;
    p.cardWhat = SecretChannel::kCardManagementKey;
    p.slot = 0x84;
    p.keyAlg = 0x03;
    view.showPrompt(p);
    text = textOf(view);
    QVERIFY(text.contains(QStringLiteral("generate a new P-384 key in your smart card's slot 84")));
    QVERIFY(text.contains(QStringLiteral("48 hexadecimal digits (3DES)")));
    QVERIFY(buttons().contains(QStringLiteral("Generate")));
    QVERIFY(view.showsMark());
    type(view, QStringLiteral("0102030405060708"));
    press(view, Qt::Key_Return);
    QCOMPARE(secret.size(), 0);
    QVERIFY(textOf(view).contains(QStringLiteral("Type 48 hexadecimal digits")));
    const QString factory = QStringLiteral("010203040506070801020304050607080102030405060708");
    type(view, QString(factory).replace(0, 1, QStringLiteral("g")));
    press(view, Qt::Key_Return);
    QCOMPARE(secret.size(), 0);
    type(view, factory);
    press(view, Qt::Key_Return);
    QCOMPARE(last(), std::optional(factory.toUtf8()));
    p.keyAlg = 0x0C;
    view.showPrompt(p);
    QVERIFY(textOf(view).contains(QStringLiteral("64 hexadecimal digits (AES-256)")));

    // The channel: decoded from B.Secret's codec; the value goes back as typed, a cancel as cancelled.
    FakeCore core;
    SecretChannel *channel = pairedChannel(core, this);
    QVERIFY(channel);
    QSignalSpy prompts(channel, &SecretChannel::promptReceived);
    core.send(80,
              proto::CardSecretPrompt{ "/usr/bin/bsecret-manager", proto::CardAction::Generate,
                                       proto::CardSecret::ManagementKey, -1, 0x84, 0x03 });
    QTRY_COMPARE(prompts.size(), 1);
    const auto got = prompts.at(0).at(0).value<SecretChannel::Prompt>();
    QCOMPARE(got.type, SecretChannel::kCardSecretPrompt);
    QCOMPARE(got.exe, QStringLiteral("/usr/bin/bsecret-manager"));
    QCOMPARE(got.cardAction, SecretChannel::kCardGenerate);
    QCOMPARE(got.cardWhat, SecretChannel::kCardManagementKey);
    QCOMPARE(got.slot, uint8_t(0x84));
    QCOMPARE(got.keyAlg, uint8_t(0x03));
    QVERIFY(SecretChannel::takesSecret(got.type));
    channel->answerSecret(got, factory.toUtf8());
    auto a = core.receive();
    QVERIFY(a);
    const auto typed = std::get<proto::UnlockAnswer>(a->answer).pin;
    QCOMPARE(QByteArray(reinterpret_cast<const char *>(typed.data()), qsizetype(typed.size())), factory.toUtf8());
    core.send(81,
              proto::CardSecretPrompt{ "/usr/bin/bsecret-manager", proto::CardAction::ChangePuk, proto::CardSecret::Puk,
                                       3, 0, 0 });
    QTRY_COMPARE(prompts.size(), 2);
    const auto puk = prompts.at(1).at(0).value<SecretChannel::Prompt>();
    QCOMPARE(puk.tries, 3);
    QCOMPARE(puk.cardWhat, SecretChannel::kCardPuk);
    channel->answerSecret(puk, std::nullopt);
    a = core.receive();
    QVERIFY(a);
    QVERIFY(std::get<proto::UnlockAnswer>(a->answer).cancelled);
}

void tst_secretprompt::channelDecodesSshSign()
{
    FakeCore core;
    SecretChannel *channel = pairedChannel(core, this);
    QVERIFY(channel);
    QSignalSpy prompts(channel, &SecretChannel::promptReceived);
    core.send(41, proto::SshSignPrompt{ "/usr/bin/ssh", "/usr/bin/bash", "bash", "bogdan", "[127.0.0.1]:2222",
                                        "SHA256:abc", "PIV AUTH", true, 3, true });
    QTRY_COMPARE(prompts.size(), 1);
    auto p = prompts.at(0).at(0).value<SecretChannel::Prompt>();
    QCOMPARE(p.type, SecretChannel::kSshSignPrompt);
    QCOMPARE(p.exe, QStringLiteral("/usr/bin/ssh"));
    QCOMPARE(p.starterName, QStringLiteral("bash"));
    QCOMPARE(p.user, QStringLiteral("bogdan"));
    QCOMPARE(p.host, QStringLiteral("[127.0.0.1]:2222"));
    QCOMPARE(p.fingerprint, QStringLiteral("SHA256:abc"));
    QCOMPARE(p.keyLabel, QStringLiteral("PIV AUTH"));
    QVERIFY(p.askPin);
    QCOMPARE(p.tries, 3);
    QVERIFY(p.untilLock);
    channel->answerConsent(p, 1); // the wrong answer type: nothing sent
    QVERIFY(!core.receive());
    channel->answerSsh(p, 2, QByteArray("123456"));
    auto a = core.receive();
    QVERIFY(a);
    QCOMPARE(a->header.type, proto::kSshSignPrompt);
    QCOMPARE(std::get<proto::SshAnswer>(a->answer).consent, proto::Consent::AllowUntilLock);
    QCOMPARE(bsecret::text(std::get<proto::SshAnswer>(a->answer).pin), std::string("123456"));

    core.send(42, proto::SshSignPrompt{ "/usr/bin/ssh", "", "", "u", "", "SHA256:x", "PIV AUTH", false, -1, false });
    QTRY_COMPARE(prompts.size(), 2);
    p = prompts.at(1).at(0).value<SecretChannel::Prompt>();
    channel->answerSsh(p, 0, QByteArray("123456")); // a no: the PIN is dropped, not sent
    a = core.receive();
    QVERIFY(a);
    QCOMPARE(std::get<proto::SshAnswer>(a->answer).consent, proto::Consent::Deny);
    QVERIFY(std::get<proto::SshAnswer>(a->answer).pin.empty());

    QProcessEnvironment session;
    session.insert(QStringLiteral("BSECRET_SSH_AGENT"), QStringLiteral("1"));
    session.insert(QStringLiteral("SSH_AUTH_SOCK"), QStringLiteral("/x"));
    session.insert(QStringLiteral("LD_PRELOAD"), QStringLiteral("/evil.so"));
    const QProcessEnvironment coreEnv = SecretChannel::coreEnvironment(session);
    QCOMPARE(coreEnv.value(QStringLiteral("BSECRET_SSH_AGENT")), QStringLiteral("1"));
    QVERIFY(!coreEnv.contains(QStringLiteral("SSH_AUTH_SOCK")));
    QVERIFY(!coreEnv.contains(QStringLiteral("LD_PRELOAD")));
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
    SecretChannel *channel = pairedChannel(core, nullptr);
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

void tst_secretprompt::coreGetsOnlyItsChannel()
{
    // A stand-in for bsecret-core that lists its descriptors: B.QS's own (here: one left open on purpose,
    // without close-on-exec) must not reach it; fd 3 must be the channel, a socket.
    QTemporaryDir home;
    const QString script = home.filePath(QStringLiteral("fake-core"));
    QFile file(script);
    QVERIFY(file.open(QIODevice::WriteOnly));
    // env is written whole before it appears (the test waits for it to exist, then reads it).
    file.write("#!/bin/sh\nls -l /proc/self/fd > \"$HOME/fds\"\nenv > \"$HOME/env.tmp\"\n"
               "mv \"$HOME/env.tmp\" \"$HOME/env\"\nexit 0\n");
    file.close();
    QVERIFY(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    const int leaked = ::open("/dev/null", O_RDONLY); // no O_CLOEXEC
    QVERIFY(leaked > 3);

    QProcessEnvironment environment;
    environment.insert(QStringLiteral("HOME"), home.path());
    environment.insert(QStringLiteral("LD_PRELOAD"), QStringLiteral("/nonexistent.so"));
    environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    SecretChannel channel(script, environment);
    channel.start();
    QTRY_VERIFY(QFile::exists(home.filePath(QStringLiteral("env"))));
    ::close(leaked);

    QFile fds(home.filePath(QStringLiteral("fds")));
    QVERIFY(fds.open(QIODevice::ReadOnly));
    const QString listing = QString::fromUtf8(fds.readAll());
    QVERIFY2(listing.contains(QRegularExpression(QStringLiteral(" 3 -> socket:"))), qPrintable(listing));
    QVERIFY2(!listing.contains(QRegularExpression(QStringLiteral(" %1 -> ").arg(leaked))), qPrintable(listing));
    QFile env(home.filePath(QStringLiteral("env")));
    QVERIFY(env.open(QIODevice::ReadOnly));
    const QString environmentSeen = QString::fromUtf8(env.readAll());
    QVERIFY(!environmentSeen.contains(QStringLiteral("LD_PRELOAD")));
    QVERIFY(environmentSeen.contains(QStringLiteral("LC_ALL=C")));
}

void tst_secretprompt::realCoreEndToEnd()
{
    // The real bsecret-core started by SecretChannel, the real bsecret client asking it to enrol,
    // and the prompts answered here as B.QS's view would. Software custodies only: never the
    // machine's card or TPM.
    QTemporaryDir root;
    QVERIFY(QDir(root.path()).mkpath(QStringLiteral("run")));
    QFile::setPermissions(root.filePath(QStringLiteral("run")), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QProcessEnvironment environment;
    environment.insert(QStringLiteral("HOME"), root.path());
    environment.insert(QStringLiteral("XDG_RUNTIME_DIR"), root.filePath(QStringLiteral("run")));
    environment.insert(QStringLiteral("XDG_DATA_HOME"), root.filePath(QStringLiteral("data")));

    SecretChannel channel(QStringLiteral(BQS_TEST_BSECRET_CORE), environment);
    QString recoveryKey;
    QList<uint16_t> seen;
    connect(&channel, &SecretChannel::promptReceived, this, [&](const SecretChannel::Prompt &p) {
        seen.append(p.type);
        if (p.type == SecretChannel::kShowSecretPrompt)
            recoveryKey = p.text;
        if (SecretChannel::takesSecret(p.type))
            channel.answerSecret(p, QByteArray("a long passphrase"));
        else
            channel.answerConsent(p, 1);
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
    QCOMPARE(seen,
             (QList<uint16_t>{ SecretChannel::kConfirmEnrolPrompt, SecretChannel::kShowSecretPrompt,
                               SecretChannel::kNewSecretPrompt }));
    QCOMPARE(recoveryKey.size(), 32);
    QTRY_VERIFY(!channel.isLocked());
    std::tie(status, out) = client({ QStringLiteral("status") });
    QCOMPARE(out, QByteArray("unlocked\ncustodies: recovery passphrase\nsingle sign-on: off\n"));

    // Single sign-on on: the real core asks B.QS to confirm (answered yes above); off asks nothing.
    seen.clear();
    std::tie(status, out) = client({ QStringLiteral("sso"), QStringLiteral("on") });
    QCOMPARE(status, 0);
    QCOMPARE(seen, QList<uint16_t>{ SecretChannel::kConfirmSsoPrompt });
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
