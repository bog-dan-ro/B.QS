#pragma once

#include <QColor>
#include <QImage>
#include <QString>
#include <QVariantMap>

namespace bqs::settings {

//! How a wallpaper is placed on each display.
enum class Placement { Centered, Stretched, Fit };

/*!
 * The desktop: backdrop colour and image, and the icons on it.
 *
 * Stored in ~/.config/bqs/desktop.ini ($BQS_DESKTOP_SETTINGS_FILE overrides).
 */
struct DesktopSettings
{
    QColor color;
    QString image;
    Placement placement = Placement::Centered;
    bool icons = true;
    //! Tracker's "Icon label outline": a halo for names on a busy wallpaper.
    bool iconLabelOutline = false;
    //! An installed icon theme, or empty for B.QS's choice.
    QString iconTheme;

    bool operator==(const DesktopSettings &) const = default;

    static DesktopSettings defaults();
    static QString defaultFile();
    //! Missing or unreadable values fall back to defaults().
    static DesktopSettings load(const QString &file = {});
    bool save(const QString &file, QString *error) const;
    bool validate(QString *error) const;

    QVariantMap toVariantMap() const;
    //! Keys that are absent keep their defaults() value.
    static DesktopSettings fromVariantMap(const QVariantMap &map);
};

//! The folder whose files are the desktop icons: $BQS_DESKTOP_DIRECTORY, else XDG's Desktop.
QString desktopDirectory();

//! Copy the launcher \a desktopFile into \a directory, where it becomes a desktop icon.
bool addDesktopShortcut(const QString &desktopFile, const QString &directory, QString *error);

//! Images above this many pixels are refused rather than decoded.
inline constexpr qint64 kMaximumWallpaperPixels = 16 * 1024 * 1024;

//! Decode \a path for use as a wallpaper, honouring EXIF orientation.
QImage readWallpaper(const QString &path, QString *error);

/*!
 * The backdrop of one display: \a settings's colour with \a wallpaper placed
 * on it. Opaque, so the compositor can upload it without blending.
 */
QImage composeBackdrop(const DesktopSettings &settings, const QImage &wallpaper, const QSize &size,
                       qreal ratio = 1.0);

} // namespace bqs::settings
