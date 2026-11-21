#pragma once

#include <QObject>
#include <QVariantMap>

namespace bqs::platform {
class DisplayManager;
}

namespace bqs::shell {

class Desktop;

/*!
 * org.bqs.Desktop: the desktop settings, for the Backgrounds preferences.
 * See settings/SettingsBus.hpp for the interface.
 */
class DesktopService final : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.bqs.Desktop")
public:
    explicit DesktopService(Desktop *desktop, QObject *parent = nullptr);

public Q_SLOTS:
    Q_SCRIPTABLE QVariantMap Settings() const;
    //! An empty string when the settings were applied, else why not.
    Q_SCRIPTABLE QString Apply(const QVariantMap &settings);

Q_SIGNALS:
    Q_SCRIPTABLE void Changed();

private:
    Desktop *m_desktop;
};

/*!
 * org.bqs.Displays: the connected displays, for the Screen preferences.
 *
 * The preview and its timed revert stay in DisplayManager, inside B.QS: a
 * Screen window that crashes, or cannot be seen on the new mode, still gets
 * the old configuration back.
 */
class DisplayService final : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.bqs.Displays")
public:
    explicit DisplayService(platform::DisplayManager *manager, QObject *parent = nullptr);

public Q_SLOTS:
    Q_SCRIPTABLE QString Screens() const;
    Q_SCRIPTABLE QString Preview(const QString &configurations);
    Q_SCRIPTABLE QString Confirm();
    Q_SCRIPTABLE QString Revert();
    Q_SCRIPTABLE bool PreviewPending() const;
    Q_SCRIPTABLE int SecondsRemaining() const;

Q_SIGNALS:
    Q_SCRIPTABLE void Changed();
    Q_SCRIPTABLE void PreviewChanged();
    Q_SCRIPTABLE void RecoveryFailed(const QString &error);

private:
    platform::DisplayManager *m_manager;
};

/*!
 * Put \a object on the session bus at \a path, under B.QS's well-known name.
 *
 * False when there is no session bus or the path is taken - a second B.QS on
 * the same bus, or a second compositor in one test process - and B.QS runs on
 * without that service.
 */
bool exportSettingsService(QObject *object, const QString &path);
void withdrawSettingsService(const QString &path);

} // namespace bqs::shell
