#include "settings/DesktopSettings.hpp"

#include "decorations/BeLook.hpp"

#include <QCoreApplication>
#include <QImageReader>
#include <QPainter>
#include <QSettings>
#include <QStandardPaths>

namespace bqs::settings {
namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("bqs::settings::DesktopSettings", text);
}

} // namespace

DesktopSettings DesktopSettings::defaults()
{
    DesktopSettings settings;
    settings.color = look::desktop();
    return settings;
}

QString DesktopSettings::defaultFile()
{
    return qEnvironmentVariable("BQS_DESKTOP_SETTINGS_FILE",
                                QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
                                        + QStringLiteral("/bqs/desktop.ini"));
}

DesktopSettings DesktopSettings::load(const QString &file)
{
    const QSettings stored(file.isEmpty() ? defaultFile() : file, QSettings::IniFormat);
    DesktopSettings settings = defaults();
    const QColor color(stored.value(QStringLiteral("color"), settings.color.name()).toString());
    if (color.isValid())
        settings.color = color;
    settings.image = stored.value(QStringLiteral("image")).toString();
    // "mode" is the key the first release wrote; the values are unchanged.
    settings.placement = Placement(qBound(0, stored.value(QStringLiteral("mode"), 0).toInt(), 2));
    settings.iconTheme = stored.value(QStringLiteral("iconTheme")).toString();
    return settings;
}

bool DesktopSettings::save(const QString &file, QString *error) const
{
    QSettings stored(file.isEmpty() ? defaultFile() : file, QSettings::IniFormat);
    stored.setValue(QStringLiteral("color"), color.name());
    stored.setValue(QStringLiteral("image"), image);
    stored.setValue(QStringLiteral("mode"), int(placement));
    // Desktop icons are gone; so are their settings, from files they were saved in.
    stored.remove(QStringLiteral("icons"));
    stored.remove(QStringLiteral("iconLabelOutline"));
    stored.setValue(QStringLiteral("iconTheme"), iconTheme);
    stored.sync();
    if (stored.status() != QSettings::NoError) {
        if (error)
            *error = tr("Could not save desktop settings.");
        return false;
    }
    return true;
}

bool DesktopSettings::validate(QString *error) const
{
    if (!color.isValid() || color.alpha() != 255 || int(placement) < 0 || int(placement) > 2) {
        if (error)
            *error = tr("Enter an opaque color, for example #336699.");
        return false;
    }
    return true;
}

QVariantMap DesktopSettings::toVariantMap() const
{
    return {
        // An invalid colour must stay invalid on the other side, and a
        // translucent one must keep its alpha, so that validate() refuses it.
        {QStringLiteral("color"), !color.isValid() ? QString()
                                  : color.name(color.alpha() == 255 ? QColor::HexRgb : QColor::HexArgb)},
        {QStringLiteral("image"), image},
        {QStringLiteral("placement"), int(placement)},
        {QStringLiteral("iconTheme"), iconTheme},
    };
}

DesktopSettings DesktopSettings::fromVariantMap(const QVariantMap &map)
{
    DesktopSettings settings = defaults();
    // An unparseable colour stays invalid, so that validate() reports it.
    if (map.contains(QStringLiteral("color")))
        settings.color = QColor(map.value(QStringLiteral("color")).toString());
    settings.image = map.value(QStringLiteral("image"), settings.image).toString();
    settings.placement = Placement(map.value(QStringLiteral("placement"), int(settings.placement)).toInt());
    settings.iconTheme = map.value(QStringLiteral("iconTheme"), settings.iconTheme).toString();
    return settings;
}

QString desktopDirectory()
{
    return qEnvironmentVariable("BQS_DESKTOP_DIRECTORY",
                                QStandardPaths::writableLocation(QStandardPaths::DesktopLocation));
}

QImage readWallpaper(const QString &path, QString *error)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize size = reader.size();
    if (!size.isValid() || qint64(size.width()) * size.height() > kMaximumWallpaperPixels) {
        if (error)
            *error = tr("Choose an image with at most 16 million pixels.");
        return {};
    }
    QImage image = reader.read();
    if (image.isNull() && error)
        *error = tr("Could not read image: %1").arg(reader.errorString());
    return image;
}

QImage composeBackdrop(const DesktopSettings &settings, const QImage &wallpaper, const QSize &size, qreal ratio)
{
    QImage image((QSizeF(size) * ratio).toSize(), QImage::Format_RGBA8888_Premultiplied);
    image.setDevicePixelRatio(ratio);
    image.fill(settings.color);
    if (wallpaper.isNull())
        return image;
    QSize target = wallpaper.size();
    if (settings.placement == Placement::Stretched)
        target = size;
    else if (settings.placement == Placement::Fit)
        target.scale(size, Qt::KeepAspectRatio);
    const QRect rect(QPoint((size.width() - target.width()) / 2, (size.height() - target.height()) / 2), target);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.drawImage(rect, wallpaper);
    return image;
}

} // namespace bqs::settings
