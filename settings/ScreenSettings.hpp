#pragma once

#include <QList>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>

namespace bqs::settings {

/*!
 * Displays as the Displays preferences see them.
 *
 * These mirror platform::DisplayConfiguration and platform::Display without
 * QtWaylandCompositor's QWaylandOutputMode, so that a preference application
 * does not link the compositor. They cross the session bus as JSON.
 */
struct ScreenMode
{
    QSize size;
    int refreshRate = 0; //!< mHz, as QWaylandOutputMode has it
    bool operator==(const ScreenMode &) const = default;
};

struct ScreenConfiguration
{
    QString id;
    ScreenMode mode;
    QPoint position;
    int dpi = 96;
    bool enabled = true;
    bool primary = false;

    qreal scale() const { return dpi / 96.0; }
    //! In logical pixels: the mode divided by the UI scale.
    QRect geometry() const { return {position, (QSizeF(mode.size) / scale()).toSize()}; }
    bool operator==(const ScreenConfiguration &) const = default;
};

struct Screen
{
    ScreenConfiguration configuration;
    QString description;
    QSize physicalSize; //!< millimetres; empty when the display does not say
    QList<ScreenMode> modes;
    //! A nested display: its window can be resized by the host.
    bool resizable = false;
    bool operator==(const Screen &) const = default;
};

QString screensToJson(const QList<Screen> &screens);
QList<Screen> screensFromJson(const QString &json);
QString configurationsToJson(const QList<ScreenConfiguration> &configurations);
QList<ScreenConfiguration> configurationsFromJson(const QString &json);

} // namespace bqs::settings
