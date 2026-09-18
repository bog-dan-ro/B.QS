#pragma once

#include <QList>
#include <QObject>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

namespace bqs::shell {

/*!
 * The desktop session: what B.QS launches and the environment it launches into.
 *
 * B.QS owns the session environment rather than inheriting it: a client started
 * from the Deskbar must talk to the B.QS socket and use the Wayland backend of
 * whatever toolkit it is built on, never the host session it was started from.
 */
class Session final : public QObject
{
    Q_OBJECT

public:
    struct Application
    {
        QString label;
        QString executable;
        QStringList arguments;
    };

    explicit Session(const QString &waylandSocket, QObject *parent = nullptr);

    const QList<Application> &applications() const;
    const QProcessEnvironment &environment() const;

    void launch(const Application &application);

    //! Tell launched clients about the X display, once XWayland has one.
    void setX11Display(const QString &display);

private:
    void discoverApplications();

    QString m_waylandSocket;
    QProcessEnvironment m_environment;
    QList<Application> m_applications;
};

} // namespace bqs::shell
