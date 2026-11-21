#pragma once

#include "settings/ScreenSettings.hpp"

#include <QDBusInterface>
#include <QObject>

namespace bqs::preferences {

//! Where Screen reads the displays and asks for a configuration.
class ScreenBackend : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;

    virtual bool isConnected() const = 0;
    virtual QList<settings::Screen> screens() = 0;
    //! Applies \a configurations; they revert unless confirmed. "" on success.
    virtual QString preview(const QList<settings::ScreenConfiguration> &configurations) = 0;
    virtual QString confirm() = 0;
    virtual QString revert() = 0;
    virtual bool previewPending() = 0;
    virtual int secondsRemaining() = 0;

Q_SIGNALS:
    void changed();
    void previewChanged();
    void recoveryFailed(const QString &error);
};

//! B.QS over the session bus: org.bqs.Displays.
class BusScreenBackend final : public ScreenBackend
{
    Q_OBJECT
public:
    explicit BusScreenBackend(QObject *parent = nullptr);

    bool isConnected() const override;
    QList<settings::Screen> screens() override;
    QString preview(const QList<settings::ScreenConfiguration> &configurations) override;
    QString confirm() override;
    QString revert() override;
    bool previewPending() override;
    int secondsRemaining() override;

private:
    QString call(const QString &method, const QVariantList &arguments = {});
    QDBusInterface m_displays;
};

} // namespace bqs::preferences
