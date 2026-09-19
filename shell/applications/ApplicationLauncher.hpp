#pragma once

#include "shell/applications/ApplicationEntry.hpp"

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

Q_SIGNALS:
    void launchFailed(const QString &desktopId, const QString &message);

private:
    QProcessEnvironment m_environment;
};

} // namespace bqs::shell
