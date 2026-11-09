#pragma once

#include <QObject>
#include <QRect>
#include <QString>
#include <QTimer>
#include <QWaylandOutputMode>
#include <functional>

namespace bqs::platform {

struct DisplayConfiguration
{
    QString id;
    QWaylandOutputMode mode;
    QPoint position;
    int dpi = 96;
    bool enabled = true;
    bool primary = false;

    qreal scale() const { return dpi / 96.0; }
    QRect geometry() const { return {position, (QSizeF(mode.size()) / scale()).toSize()}; }
    bool operator==(const DisplayConfiguration &) const = default;
};

struct Display
{
    DisplayConfiguration configuration;
    QString description;
    QSize physicalSize;
    QList<QWaylandOutputMode> modes;
    // Nested outputs can also be resized freely by the host window manager.
    bool resizable = false;
};

//! Backend-independent display settings, including preview and recovery.
class DisplayManager final : public QObject
{
    Q_OBJECT
public:
    using Configurations = QList<DisplayConfiguration>;
    using Apply = std::function<bool(const Configurations &, QString *)>;

    explicit DisplayManager(QObject *parent = nullptr, const QString &settingsFile = {});
    const QList<Display> &displays() const { return m_displays; }
    Configurations configurations() const;
    void setDisplays(const QList<Display> &displays);
    void updateMode(const QString &id, const QWaylandOutputMode &mode);
    void setApplyHandler(Apply apply) { m_apply = std::move(apply); }
    bool preview(const Configurations &configurations, QString *error = nullptr, int timeoutMs = 15000);
    bool confirm(QString *error = nullptr);
    bool revert(QString *error = nullptr);
    bool restoreSaved(QString *error = nullptr);
    bool previewPending() const { return m_timer.isActive(); }
    int secondsRemaining() const;
    QRect desktopGeometry() const;
    QRect primaryGeometry() const;
    QRect geometryAt(const QPoint &point) const;
    QPoint constrainPointer(const QPoint &point) const;
    static bool validate(const QList<Display> &displays, const Configurations &configurations, QString *error);

Q_SIGNALS:
    void changed();
    void previewChanged();
    void recoveryFailed(const QString &error);

private:
    bool apply(const Configurations &configurations, QString *error);
    QString settingsFile() const;
    QList<Display> m_displays;
    Configurations m_previous;
    Apply m_apply;
    QTimer m_timer;
    QString m_settingsFile;
};

} // namespace bqs::platform
