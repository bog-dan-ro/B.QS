#pragma once

#include "shell/ShellWidget.hpp"
#include "settings/DesktopSettings.hpp"
#include "shell/applications/ApplicationEntry.hpp"

#include <QColor>
#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QIcon>
#include <QUrl>
#include <optional>

namespace bqs::shell {

class Desktop final : public QObject
{
    Q_OBJECT
public:
    using Options = settings::DesktopSettings;
    using Mode = settings::Placement;
    struct Icon {
        QString name;
        QIcon icon;
        QUrl url;
        std::optional<ApplicationEntry> application;
    };

    explicit Desktop(const QString &settingsFile = {}, const QString &directory = {}, QObject *parent = nullptr);
    const Options &options() const { return m_options; }
    const QImage &wallpaper() const { return m_wallpaper; }
    const QList<Icon> &icons() const { return m_icons; }
    QString directory() const { return m_directory; }
    //! Validate, load the wallpaper and save. The icon theme changes at once.
    bool apply(const Options &options, QString *error);
    bool addShortcut(const ApplicationEntry &application, QString *error);
    void refreshIcons();
    //! Opaque image, composed only after settings/output changes. Byte ordered on SPARC.
    QImage backdrop(const QSize &size, qreal ratio = 1.0) const;

Q_SIGNALS:
    void changed();
    void iconsChanged();
    //! Everything showing a themed icon must look it up again.
    void iconThemeChanged();

private:
    Options m_options;
    QImage m_wallpaper;
    QString m_settingsFile;
    QString m_directory;
    QList<Icon> m_icons;
    QFileSystemWatcher m_watcher;
};

//! A cached backdrop below client windows; never an input-occluding shell layer.
class DesktopView final : public ShellWidget
{
    Q_OBJECT
public:
    explicit DesktopView(Desktop *desktop, bool primary);
    //! Where icon \a index is drawn and hit: its picture and its label together.
    QRect iconRect(int index) const;
    void press(const QPoint &position);
    bool handleKey(QKeyEvent *event);
    void activateSelection();

Q_SIGNALS:
    void activated(const QUrl &url, const std::optional<ApplicationEntry> &application);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    struct Cell
    {
        QRect icon;
        QRect label;
        QStringList lines;
    };
    void select(int index);
    void layoutIcons();
    int rows() const;
    Desktop *m_desktop;
    bool m_primary;
    QImage m_backdrop;
    QList<Cell> m_cells;
    int m_selected = -1;
    int m_lastClicked = -1;
    QElapsedTimer m_clickTime;
};

} // namespace bqs::shell
