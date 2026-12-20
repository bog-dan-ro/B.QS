#pragma once

#include "shell/applications/ApplicationEntry.hpp"

#include <QHash>
#include <QObject>
#include <QProcessEnvironment>
#include <QUrl>

#include <optional>

namespace bqs::shell {

class ApplicationLauncher final : public QObject
{
    Q_OBJECT

public:
    struct Command
    {
        QString program;
        QStringList arguments;

        bool operator==(const Command &other) const = default;
    };

    explicit ApplicationLauncher(QObject *parent = nullptr);

    void setEnvironment(const QProcessEnvironment &environment);
    const QProcessEnvironment &environment() const;

    static std::optional<Command> commandFor(const ApplicationEntry &application, const QList<QUrl> &urls = {});
    bool launch(const ApplicationEntry &application, const QList<QUrl> &urls = {});

    /*!
     * B.Secret's single sign-on (B.Secret docs/sso.md): the program this launcher started, as a canonical path,
     * for the process whose pidfd has inode \a inode - only while it runs, and only if it came from a system
     * desktop entry, with no file or URL arguments and not in a terminal. Empty otherwise.
     */
    QString launchedProgram(quint64 inode) const;
    //! Where system desktop entries live: /usr/share/applications (tests point it elsewhere).
    void setSystemApplications(const QString &directory);

Q_SIGNALS:
    void launchFailed(const QString &desktopId, const QString &message);

private:
    bool systemLaunch(const ApplicationEntry &application, const QList<QUrl> &urls) const;
    QString resolve(const QString &program) const;

    QProcessEnvironment m_environment;
    QString m_systemApplications;
    QHash<quint64, QString> m_launches; // pidfd inode -> the canonical program
};

} // namespace bqs::shell
