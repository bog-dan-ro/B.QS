#pragma once

#include "settings/DesktopSettings.hpp"

#include <QHash>
#include <QImage>
#include <QWidget>
#include <array>

class QComboBox;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;

namespace bqs::preferences {

class DesktopBackend;

/*!
 * Desktop: the desktop colour and wallpaper, and the icon theme, after Haiku's
 * preferences of the same name (reference/haiku/prefs-1.png). Nothing changes
 * until Apply; Revert returns to what is applied.
 */
class DesktopWindow final : public QWidget
{
    Q_OBJECT
public:
    explicit DesktopWindow(DesktopBackend *backend, QWidget *parent = nullptr);

    //! What Apply would send.
    settings::DesktopSettings draft() const;
    //! Folders searched for wallpapers to offer in the Image list.
    static QStringList wallpaperFolders();
    //! (name, path) of the wallpapers in wallpaperFolders(), sorted by name,
    //! with the image of each package that best fits \a screen.
    static QList<QPair<QString, QString>> installedWallpapers(const QSize &screen);

private:
    void load(const settings::DesktopSettings &settings);
    void populateImages(const QString &current);
    void chooseImage();
    void updatePreview();
    void updateButtons();
    void apply();
    QImage previewWallpaper(const QString &path, const QSize &screen, const QSize &preview);

    DesktopBackend *m_backend;
    settings::DesktopSettings m_applied;
    QComboBox *m_image = nullptr;
    QComboBox *m_placement = nullptr;
    QComboBox *m_iconTheme = nullptr;
    std::array<QSlider *, 3> m_channels {};
    std::array<QSpinBox *, 3> m_channelValues {};
    QLabel *m_swatch = nullptr;
    QLabel *m_preview = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_revert = nullptr;
    QPushButton *m_apply = nullptr;
    QSize m_screenSize;
    QList<QPair<QString, QString>> m_wallpapers;
    //! Decoded at preview scale; the key holds the path and the scale.
    QHash<QString, QImage> m_thumbnails;
    bool m_loading = false;
};

} // namespace bqs::preferences
