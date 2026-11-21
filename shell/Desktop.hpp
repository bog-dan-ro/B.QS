#pragma once

#include "shell/ShellWidget.hpp"
#include "settings/DesktopSettings.hpp"

#include <QImage>
#include <QString>

namespace bqs::shell {

//! The desktop's settings, and the wallpaper they name, decoded once.
class Desktop final : public QObject
{
    Q_OBJECT
public:
    using Options = settings::DesktopSettings;
    using Mode = settings::Placement;

    explicit Desktop(const QString &settingsFile = {}, const QString &directory = {}, QObject *parent = nullptr);
    const Options &options() const { return m_options; }
    const QImage &wallpaper() const { return m_wallpaper; }
    //! The user's Desktop folder, which the desktop menu opens.
    QString directory() const { return m_directory; }
    //! Validate, load the wallpaper and save. The icon theme changes at once.
    bool apply(const Options &options, QString *error);
    //! Opaque image, composed only after settings/output changes. Byte ordered on SPARC.
    QImage backdrop(const QSize &size, qreal ratio = 1.0) const;

Q_SIGNALS:
    void changed();
    //! Everything showing a themed icon must look it up again.
    void iconThemeChanged();

private:
    Options m_options;
    QImage m_wallpaper;
    QString m_settingsFile;
    QString m_directory;
};

/*!
 * The wallpaper on one display, cached below the client windows. Never an
 * input-occluding shell layer: B.QS draws it only where it is exposed, and only
 * when there is a wallpaper - a plain colour is cleared, not drawn.
 */
class DesktopView final : public ShellWidget
{
    Q_OBJECT
public:
    explicit DesktopView(Desktop *desktop);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    Desktop *m_desktop;
    QImage m_backdrop;
};

} // namespace bqs::shell
