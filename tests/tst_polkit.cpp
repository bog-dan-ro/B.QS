// The polkit authentication dialog: what it shows and what it hands back.
// The conversation with polkitd is Listener's and needs a live polkitd; this
// covers the view on its own.
#include "apps/polkit/AuthDialog.hpp"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>

using bqs::polkit::AuthDialog;

class tst_polkit : public QObject
{
    Q_OBJECT

private slots:
    void fieldIsDisabledUntilPamAsks();
    void passwordIsHiddenAndSentOnce();
    void echoPromptShowsText();
    void cancelEmitsOnceAndDismissDoesNot();
    void identityChooserOnlyForSeveral();
    void detailsAreHiddenWhenEmpty();
    void statusShowsText();
};

static QLineEdit *field(AuthDialog &dialog)
{
    return dialog.findChild<QLineEdit *>();
}

void tst_polkit::fieldIsDisabledUntilPamAsks()
{
    AuthDialog dialog;
    dialog.show();
    QVERIFY(!field(dialog)->isEnabled());
    dialog.setPrompt(QStringLiteral("Password:"), false);
    QVERIFY(field(dialog)->isEnabled());
}

void tst_polkit::passwordIsHiddenAndSentOnce()
{
    AuthDialog dialog;
    dialog.show();
    // Focus only moves in an active window, which is where the Enter bug lives.
    QVERIFY(QTest::qWaitForWindowActive(&dialog));
    QSignalSpy responses(&dialog, &AuthDialog::responseEntered);
    QSignalSpy cancelled(&dialog, &AuthDialog::cancelled);
    dialog.setPrompt(QStringLiteral("Password:"), false);
    QCOMPARE(field(dialog)->echoMode(), QLineEdit::Password);
    QTest::keyClicks(field(dialog), QStringLiteral("secret"));
    QTest::keyClick(field(dialog), Qt::Key_Return);
    QCOMPARE(responses.count(), 1);
    // Submitting disables the field and moves the focus; the same Enter must not
    // then reach the dialog and press whichever button took the focus (it once
    // pressed Cancel, ending every request that was answered with the keyboard).
    QCOMPARE(cancelled.count(), 0);
    QVERIFY(dialog.isVisible());
    QCOMPARE(responses.first().first().toString(), QStringLiteral("secret"));
    // Cleared, and locked while PAM checks: a second Return must not resend.
    QVERIFY(field(dialog)->text().isEmpty());
    QVERIFY(!field(dialog)->isEnabled());
    QTest::keyClick(field(dialog), Qt::Key_Return);
    QCOMPARE(responses.count(), 1);
}

void tst_polkit::echoPromptShowsText()
{
    AuthDialog dialog;
    dialog.setPrompt(QStringLiteral("Username:"), true);
    QCOMPARE(field(dialog)->echoMode(), QLineEdit::Normal);
}

void tst_polkit::cancelEmitsOnceAndDismissDoesNot()
{
    AuthDialog dialog;
    dialog.show();
    QSignalSpy cancelled(&dialog, &AuthDialog::cancelled);
    dialog.setPrompt(QStringLiteral("Password:"), false);
    QTest::keyClick(&dialog, Qt::Key_Escape);
    QCOMPARE(cancelled.count(), 1);
    QVERIFY(!dialog.isVisible());

    dialog.show();
    dialog.dismiss();
    QCOMPARE(cancelled.count(), 1);
    QVERIFY(!dialog.isVisible());
}

void tst_polkit::identityChooserOnlyForSeveral()
{
    AuthDialog dialog;
    dialog.show();
    auto *chooser = dialog.findChild<QComboBox *>();
    QVERIFY(chooser);
    dialog.setIdentities({ QStringLiteral("root") }, 0);
    QVERIFY(!chooser->isVisible());
    dialog.setIdentities({ QStringLiteral("root"), QStringLiteral("bogdan") }, 1);
    QVERIFY(chooser->isVisible());
    QCOMPARE(chooser->currentText(), QStringLiteral("bogdan"));

    // Setting the list is not the user's choice, and must not look like one.
    QSignalSpy chosen(&dialog, &AuthDialog::identityChosen);
    dialog.setIdentities({ QStringLiteral("a"), QStringLiteral("b") }, 0);
    QCOMPARE(chosen.count(), 0);
}

void tst_polkit::detailsAreHiddenWhenEmpty()
{
    AuthDialog dialog;
    dialog.show();
    dialog.setDetails({ QStringLiteral("device: /dev/sdb1") });
    bool shown = false;
    for (QLabel *label : dialog.findChildren<QLabel *>())
        shown = shown || (label->isVisible() && label->text() == QLatin1String("device: /dev/sdb1"));
    QVERIFY(shown);
    dialog.setDetails({});
    for (QLabel *label : dialog.findChildren<QLabel *>())
        QVERIFY(!(label->isVisible() && label->text().startsWith(QLatin1String("device:"))));
}

void tst_polkit::statusShowsText()
{
    AuthDialog dialog;
    dialog.show();
    dialog.setStatus(QStringLiteral("Authentication failed. Try again."), true);
    bool shown = false;
    for (QLabel *label : dialog.findChildren<QLabel *>())
        shown = shown || label->text() == QLatin1String("Authentication failed. Try again.");
    QVERIFY(shown);
}

QTEST_MAIN(tst_polkit)
#include "tst_polkit.moc"
