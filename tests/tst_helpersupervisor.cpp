// HelperSupervisor: which deaths are restarted and which are final.
#include "shell/HelperSupervisor.hpp"

#include <QProcessEnvironment>
#include <QTest>

using bqs::shell::HelperSupervisor;

class tst_helpersupervisor : public QObject
{
    Q_OBJECT

private slots:
    void restartsAfterACrash();
    void finalExitCodeIsNotRestarted();
    void givesUpOnAHelperThatKeepsDying();
    void missingProgramGivesUp();
    void stopEndsTheHelperForGood();
    void prepareRunsBeforeEveryStart();
    void prepareCanRefuse();
};

static HelperSupervisor::Policy fast()
{
    HelperSupervisor::Policy policy;
    policy.finalExitCodes = { 0, 2 };
    policy.restartDelay = std::chrono::milliseconds(20);
    return policy;
}

static HelperSupervisor *shellHelper(const QString &script, const HelperSupervisor::Policy &policy, QObject *parent)
{
    return new HelperSupervisor(QStringLiteral("/bin/sh"), { QStringLiteral("-c"), script },
                                QProcessEnvironment::systemEnvironment(), policy, parent);
}

void tst_helpersupervisor::restartsAfterACrash()
{
    auto policy = fast();
    policy.maxQuickFailures = 100;
    HelperSupervisor *helper = shellHelper(QStringLiteral("kill -SEGV $$"), policy, this);
    helper->start();
    QTRY_VERIFY_WITH_TIMEOUT(helper->restarts() >= 2, 5000);
    QVERIFY(!helper->gaveUp());
    delete helper;
}

void tst_helpersupervisor::finalExitCodeIsNotRestarted()
{
    for (int code : { 0, 2 }) {
        HelperSupervisor *helper = shellHelper(QStringLiteral("exit %1").arg(code), fast(), this);
        helper->start();
        QTRY_VERIFY_WITH_TIMEOUT(helper->gaveUp(), 5000);
        QCOMPARE(helper->restarts(), 0);
        delete helper;
    }
}

void tst_helpersupervisor::givesUpOnAHelperThatKeepsDying()
{
    HelperSupervisor *helper = shellHelper(QStringLiteral("exit 1"), fast(), this);
    helper->start();
    QTRY_VERIFY_WITH_TIMEOUT(helper->gaveUp(), 5000);
    // Five quick deaths in a row: the first start plus four restarts.
    QCOMPARE(helper->restarts(), 4);
    delete helper;
}

void tst_helpersupervisor::missingProgramGivesUp()
{
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("cannot start")));
    HelperSupervisor helper(QStringLiteral("/nonexistent/bqs-helper"), {}, QProcessEnvironment::systemEnvironment(),
                            fast());
    helper.start();
    QTRY_VERIFY_WITH_TIMEOUT(helper.gaveUp(), 5000);
    QCOMPARE(helper.restarts(), 0);
}

void tst_helpersupervisor::stopEndsTheHelperForGood()
{
    HelperSupervisor helper(QStringLiteral("/bin/sleep"), { QStringLiteral("60") },
                            QProcessEnvironment::systemEnvironment(), fast());
    helper.start();
    QTRY_VERIFY_WITH_TIMEOUT(helper.isRunning(), 5000);
    helper.stop();
    QVERIFY(!helper.isRunning());
    QTest::qWait(150);
    QVERIFY(!helper.isRunning());
    QCOMPARE(helper.restarts(), 0);
}

void tst_helpersupervisor::prepareRunsBeforeEveryStart()
{
    HelperSupervisor::Policy policy = fast();
    policy.maxQuickFailures = 3;
    HelperSupervisor *helper = shellHelper(QStringLiteral("exit 1"), policy, this);
    int prepared = 0, exited = 0;
    helper->setPrepare([&](QProcess &process) {
        ++prepared;
        // What a prepare is for: something set up per run, here an argument the run sees.
        process.setArguments({ QStringLiteral("-c"), QStringLiteral("exit 1"), QString::number(prepared) });
        return true;
    });
    connect(helper, &HelperSupervisor::exited, this, [&] { ++exited; });
    helper->start();
    QTRY_VERIFY(helper->gaveUp());
    QCOMPARE(prepared, 3);
    QCOMPARE(exited, 3);
}

void tst_helpersupervisor::prepareCanRefuse()
{
    HelperSupervisor *helper = shellHelper(QStringLiteral("exit 0"), fast(), this);
    helper->setPrepare([](QProcess &) { return false; });
    helper->start();
    QVERIFY(helper->gaveUp());
    QVERIFY(!helper->isRunning());
}

QTEST_MAIN(tst_helpersupervisor)
#include "tst_helpersupervisor.moc"
