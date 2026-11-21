#pragma once

#include "settings/DesktopSettings.hpp"

#include <QDBusInterface>
#include <QObject>
#include <QSize>

namespace bqs::preferences {

//! Where Backgrounds reads and applies the desktop settings.
class DesktopBackend : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;

    //! False when B.QS cannot be reached; apply() then only saves.
    virtual bool isConnected() const = 0;
    virtual settings::DesktopSettings settings() = 0;
    //! An empty string on success, else why not.
    virtual QString apply(const settings::DesktopSettings &settings) = 0;
    //! The primary display's logical size, for the shape of the preview.
    virtual QSize screenSize() = 0;

Q_SIGNALS:
    void changed();
};

//! B.QS over the session bus: org.bqs.Desktop and org.bqs.Displays.
class BusDesktopBackend final : public DesktopBackend
{
    Q_OBJECT
public:
    explicit BusDesktopBackend(QObject *parent = nullptr);

    bool isConnected() const override;
    settings::DesktopSettings settings() override;
    QString apply(const settings::DesktopSettings &settings) override;
    QSize screenSize() override;

private:
    QDBusInterface m_desktop;
    QDBusInterface m_displays;
};

} // namespace bqs::preferences
