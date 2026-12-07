#include "shell/HelperSupervisor.hpp"

#include <QDateTime>
#include <QDebug>

namespace bqs::shell {

HelperSupervisor::HelperSupervisor(const QString &program, const QStringList &arguments,
                                   const QProcessEnvironment &environment, const Policy &policy, QObject *parent)
    : QObject(parent), m_program(program), m_policy(policy)
{
    m_process.setProgram(program);
    m_process.setArguments(arguments);
    m_process.setProcessEnvironment(environment);
    m_process.setProcessChannelMode(QProcess::ForwardedChannels);
    m_restartTimer.setSingleShot(true);
    connect(&m_restartTimer, &QTimer::timeout, this, &HelperSupervisor::launch);
    connect(&m_process, &QProcess::finished, this, &HelperSupervisor::handleFinished);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return; // a crash is reported through finished()
        qWarning().noquote() << "B.QS cannot start" << m_program << "-" << m_process.errorString();
        m_gaveUp = true;
    });
}

HelperSupervisor::~HelperSupervisor()
{
    stop();
}

void HelperSupervisor::start()
{
    m_stopping = false;
    m_gaveUp = false;
    m_quickFailures = 0;
    launch();
}

void HelperSupervisor::stop()
{
    m_stopping = true;
    m_restartTimer.stop();
    if (m_process.state() == QProcess::NotRunning)
        return;
    m_process.terminate();
    if (!m_process.waitForFinished(1000)) {
        m_process.kill();
        m_process.waitForFinished(1000);
    }
}

bool HelperSupervisor::isRunning() const
{
    return m_process.state() != QProcess::NotRunning;
}

void HelperSupervisor::launch()
{
    if (m_stopping || m_gaveUp || m_process.state() != QProcess::NotRunning)
        return;
    if (m_prepare && !m_prepare(m_process)) {
        qWarning().noquote() << "B.QS cannot prepare" << m_program << "- not starting it";
        m_gaveUp = true;
        return;
    }
    m_startedAt = QDateTime::currentMSecsSinceEpoch();
    m_process.start();
    qInfo().noquote() << "B.QS started" << m_program;
}

void HelperSupervisor::handleFinished(int exitCode, QProcess::ExitStatus status)
{
    emit exited();
    if (m_stopping)
        return;
    if (status == QProcess::NormalExit && m_policy.finalExitCodes.contains(exitCode)) {
        qInfo().noquote() << m_program << "ended with status" << exitCode << "- not starting it again";
        m_gaveUp = true;
        return;
    }
    const qint64 ranFor = QDateTime::currentMSecsSinceEpoch() - m_startedAt;
    m_quickFailures = ranFor < m_policy.quickLimit.count() ? m_quickFailures + 1 : 1;
    if (m_quickFailures >= m_policy.maxQuickFailures) {
        qWarning().noquote() << m_program << "keeps dying at start; giving up";
        m_gaveUp = true;
        return;
    }
    qWarning().noquote() << m_program
                         << (status == QProcess::CrashExit ? QStringLiteral("crashed")
                                                           : QStringLiteral("exited with status %1").arg(exitCode))
                         << "- restarting";
    ++m_restarts;
    m_restartTimer.start(m_policy.restartDelay);
}

} // namespace bqs::shell
