#pragma once

#include <QObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <functional>

namespace bqs::shell {

/*!
 * Keeps one helper process of the session running: the polkit authentication
 * agent today. B.QS itself must not depend on the helper - without it only the
 * helper's job goes undone - so a helper that dies is started again, but not
 * forever and not when it left on purpose.
 *
 * Restarted: a crash, a signal, or a non-zero exit. Not restarted: an exit
 * status in \a finalExitCodes (the helper saying "nothing I do will change
 * this", or "already running"), a program that cannot be started at all, and
 * \a maxQuickFailures deaths in a row each within \a quickLimit of starting.
 */
class HelperSupervisor final : public QObject
{
    Q_OBJECT

public:
    struct Policy
    {
        QList<int> finalExitCodes{ 0 };
        int maxQuickFailures = 5;
        std::chrono::milliseconds quickLimit{ 30'000 };
        std::chrono::milliseconds restartDelay{ 1'000 };
    };

    HelperSupervisor(const QString &program, const QStringList &arguments, const QProcessEnvironment &environment,
                     const Policy &policy, QObject *parent = nullptr);
    ~HelperSupervisor() override;

    /*!
     * Run \a prepare before every start, restarts included, to set up what one run needs - a fresh
     * socketpair for the helper's fd 3, say. Returning false gives up instead of starting.
     */
    void setPrepare(std::function<bool(QProcess &)> prepare) { m_prepare = std::move(prepare); }

    void start();
    //! Stop the helper and do not start it again.
    void stop();

    bool isRunning() const;
    //! Times the helper was started after dying, for tests.
    int restarts() const { return m_restarts; }
    //! True once the supervisor decided not to start it again.
    bool gaveUp() const { return m_gaveUp; }

Q_SIGNALS:
    //! The helper ended, for whatever reason; emitted before any restart is scheduled.
    void exited();

private:
    void launch();
    void handleFinished(int exitCode, QProcess::ExitStatus status);

    QProcess m_process;
    std::function<bool(QProcess &)> m_prepare;
    QTimer m_restartTimer;
    QString m_program;
    Policy m_policy;
    qint64 m_startedAt = 0;
    int m_quickFailures = 0;
    int m_restarts = 0;
    bool m_stopping = false;
    bool m_gaveUp = false;
};

} // namespace bqs::shell
