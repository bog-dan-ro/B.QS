#pragma once

#include <QObject>
#include <QProcessEnvironment>
#include <QString>
#include <QUrl>

#include "shell/applications/ApplicationEntry.hpp"

namespace bqs::shell {

class ApplicationLauncher;
class ApplicationRegistry;
class DesktopMenu;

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
    explicit Session(const QString &waylandSocket, QObject *parent = nullptr);

    const QList<ApplicationEntry> &applications() const;
    const DesktopMenu &desktopMenu() const;
    const QProcessEnvironment &environment() const;
    ApplicationRegistry *applicationRegistry() const;

    void launch(const ApplicationEntry &application, const QList<QUrl> &urls = {});

    //! Tell launched clients about the X display, once XWayland has one.
    void setX11Display(const QString &display);

Q_SIGNALS:
    void applicationsChanged();

private:
    QString m_waylandSocket;
    QProcessEnvironment m_environment;
    ApplicationRegistry *m_applicationRegistry = nullptr;
    ApplicationLauncher *m_applicationLauncher = nullptr;
};

} // namespace bqs::shell
