#include "shell/applications/ApplicationLauncher.hpp"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace bqs::shell {
namespace {

std::optional<QStringList> tokenize(const QString &commandLine)
{
    QStringList words;
    QString word;
    bool quoted = false;
    bool escaped = false;
    bool haveWord = false;
    for (const QChar character : commandLine) {
        if (escaped) {
            word.append(character);
            escaped = false;
            haveWord = true;
        } else if (character == QLatin1Char('\\')) {
            escaped = true;
            haveWord = true;
        } else if (character == QLatin1Char('"')) {
            quoted = !quoted;
            haveWord = true;
        } else if (character.isSpace() && !quoted) {
            if (haveWord) {
                words.append(word);
                word.clear();
                haveWord = false;
            }
        } else {
            word.append(character);
            haveWord = true;
        }
    }
    if (quoted || escaped)
        return std::nullopt;
    if (haveWord)
        words.append(word);
    return words;
}

QString urlArgument(const QUrl &url, bool fileOnly)
{
    if (fileOnly)
        return url.isLocalFile() ? url.toLocalFile() : QString();
    return url.toString(QUrl::FullyEncoded);
}

std::optional<QString> expandWord(const QString &word, const ApplicationEntry &application, const QList<QUrl> &urls)
{
    QString result;
    for (qsizetype index = 0; index < word.size(); ++index) {
        if (word.at(index) != QLatin1Char('%')) {
            result.append(word.at(index));
            continue;
        }
        if (++index >= word.size())
            return std::nullopt;
        switch (word.at(index).unicode()) {
        case '%':
            result.append(QLatin1Char('%'));
            break;
        case 'c':
            result.append(application.name);
            break;
        case 'k':
            result.append(application.desktopFile);
            break;
        case 'f':
            if (!urls.isEmpty())
                result.append(urlArgument(urls.first(), true));
            break;
        case 'u':
            if (!urls.isEmpty())
                result.append(urlArgument(urls.first(), false));
            break;
        case 'd':
        case 'D':
        case 'n':
        case 'N':
        case 'v':
        case 'm':
            break;
        default:
            return std::nullopt;
        }
    }
    return result;
}

// The inode of a pidfd of pid: names that process for the boot (pidfs), whatever it execs later.
quint64 pidfdInode(qint64 pid)
{
    const int fd = int(syscall(SYS_pidfd_open, pid_t(pid), 0));
    if (fd < 0)
        return 0;
    struct stat st{};
    const bool ok = fstat(fd, &st) == 0;
    ::close(fd);
    return ok ? quint64(st.st_ino) : 0;
}

} // namespace

ApplicationLauncher::ApplicationLauncher(QObject *parent)
    : QObject(parent), m_environment(QProcessEnvironment::systemEnvironment())
{
    setSystemApplications(QStringLiteral("/usr/share/applications"));
}

void ApplicationLauncher::setSystemApplications(const QString &directory)
{
    m_systemApplications = QFileInfo(directory).canonicalFilePath();
}

QString ApplicationLauncher::launchedProgram(quint64 inode) const
{
    return m_launches.value(inode);
}

// From the system's applications directory (only root can put a file or link there), started as the entry
// says: no file or URL from elsewhere, no terminal around it.
bool ApplicationLauncher::systemLaunch(const ApplicationEntry &application, const QList<QUrl> &urls) const
{
    if (!urls.isEmpty() || application.terminal || application.desktopFile.isEmpty() || m_systemApplications.isEmpty())
        return false;
    const QString file = QFileInfo(application.desktopFile).canonicalFilePath();
    return file.startsWith(m_systemApplications + QLatin1Char('/'));
}

// The program as an absolute path, found on the launch environment's PATH: what runs is what is recorded.
QString ApplicationLauncher::resolve(const QString &program) const
{
    if (program.contains(QLatin1Char('/')))
        return QFileInfo(program).absoluteFilePath();
    const QString path = m_environment.value(QStringLiteral("PATH"));
    return path.isEmpty() ? QStandardPaths::findExecutable(program)
                          : QStandardPaths::findExecutable(program, path.split(QLatin1Char(':'), Qt::SkipEmptyParts));
}

void ApplicationLauncher::setEnvironment(const QProcessEnvironment &environment)
{
    m_environment = environment;
}

const QProcessEnvironment &ApplicationLauncher::environment() const
{
    return m_environment;
}

std::optional<ApplicationLauncher::Command> ApplicationLauncher::commandFor(const ApplicationEntry &application,
                                                                            const QList<QUrl> &urls)
{
    const std::optional<QStringList> words = tokenize(application.exec);
    if (!words || words->isEmpty())
        return std::nullopt;

    QStringList expanded;
    for (const QString &word : *words) {
        if (word == QLatin1String("%F") || word == QLatin1String("%U")) {
            const bool filesOnly = word == QLatin1String("%F");
            for (const QUrl &url : urls) {
                const QString argument = urlArgument(url, filesOnly);
                if (!argument.isEmpty())
                    expanded.append(argument);
            }
            continue;
        }
        if (word == QLatin1String("%i")) {
            if (!application.icon.isEmpty())
                expanded.append({ QStringLiteral("--icon"), application.icon });
            continue;
        }
        const std::optional<QString> value = expandWord(word, application, urls);
        if (!value)
            return std::nullopt;
        if (!value->isEmpty())
            expanded.append(*value);
    }
    if (expanded.isEmpty())
        return std::nullopt;

    Command command{ expanded.takeFirst(), expanded };
    if (application.terminal) {
        QString terminal;
        for (const QString &candidate :
             { QStringLiteral("x-terminal-emulator"), QStringLiteral("foot"), QStringLiteral("konsole"),
               QStringLiteral("kgx"), QStringLiteral("alacritty") }) {
            terminal = QStandardPaths::findExecutable(candidate);
            if (!terminal.isEmpty())
                break;
        }
        if (terminal.isEmpty())
            return std::nullopt;
        QStringList terminalArguments{ QStringLiteral("-e"), command.program };
        terminalArguments.append(command.arguments);
        command = { terminal, terminalArguments };
    }
    return command;
}

bool ApplicationLauncher::launch(const ApplicationEntry &application, const QList<QUrl> &urls)
{
    const std::optional<Command> command = commandFor(application, urls);
    if (!command) {
        emit launchFailed(application.id, QStringLiteral("Invalid desktop-entry Exec command"));
        return false;
    }

    const QString program = resolve(command->program);
    auto *process = new QProcess(this);
    process->setProgram(program.isEmpty() ? command->program : program);
    process->setArguments(command->arguments);
    process->setProcessEnvironment(m_environment);
    if (!application.workingDirectory.isEmpty())
        process->setWorkingDirectory(application.workingDirectory);
    process->setProcessChannelMode(QProcess::ForwardedChannels);
    connect(process, &QProcess::errorOccurred, this,
            [this, process, id = application.id](QProcess::ProcessError error) {
                emit launchFailed(id, process->errorString());
                if (error == QProcess::FailedToStart)
                    process->deleteLater();
            });
    connect(process, &QProcess::finished, process, &QProcess::deleteLater);
    process->start();
    qInfo().noquote() << "B.QS launched" << command->program << command->arguments;
    // Recorded before the event loop runs again: the child cannot be reaped before that, and B.Secret's
    // question about it is answered from the event loop too.
    const QString canonical = QFileInfo(program).canonicalFilePath();
    if (const quint64 inode = systemLaunch(application, urls) && !canonical.isEmpty() && process->processId() > 0
                ? pidfdInode(process->processId())
                : 0) {
        m_launches.insert(inode, canonical);
        const auto forget = [this, inode] { m_launches.remove(inode); };
        connect(process, &QProcess::finished, this, forget);
        connect(process, &QProcess::errorOccurred, this, [forget](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                forget();
        });
    }
    return true;
}

} // namespace bqs::shell
