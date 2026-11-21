#include "shell/Desktop.hpp"

#include "shell/applications/ApplicationIcon.hpp"

#include <QPainter>

namespace bqs::shell {

Desktop::Desktop(const QString &settingsFile, const QString &directory, QObject *parent)
    : QObject(parent),
      m_settingsFile(settingsFile.isEmpty() ? settings::DesktopSettings::defaultFile() : settingsFile),
      m_directory(directory.isEmpty() ? settings::desktopDirectory() : directory)
{
    m_options = settings::DesktopSettings::load(m_settingsFile);
    if (!m_options.image.isEmpty())
        m_wallpaper = settings::readWallpaper(m_options.image, nullptr);
}

bool Desktop::apply(const Options &options, QString *error)
{
    if (!options.validate(error))
        return false;
    QImage image = m_wallpaper;
    if (options.image != m_options.image || (image.isNull() && !options.image.isEmpty())) {
        image = options.image.isEmpty() ? QImage() : settings::readWallpaper(options.image, error);
        if (!options.image.isEmpty() && image.isNull())
            return false;
    }
    if (!options.save(m_settingsFile, error))
        return false;
    const bool themeChanged = options.iconTheme != m_options.iconTheme;
    m_options = options;
    m_wallpaper = image;
    if (themeChanged) {
        configureApplicationIconTheme(m_options.iconTheme);
        emit iconThemeChanged();
    }
    emit changed();
    return true;
}

QImage Desktop::backdrop(const QSize &size, qreal ratio) const
{
    return settings::composeBackdrop(m_options, m_wallpaper, size, ratio);
}

DesktopView::DesktopView(Desktop *desktop) : m_desktop(desktop)
{
    setObjectName(QStringLiteral("desktop"));
    connect(desktop, &Desktop::changed, this, [this] {
        m_backdrop = QImage();
        invalidate();
        update();
    });
}

void DesktopView::resizeEvent(QResizeEvent *event)
{
    m_backdrop = QImage();
    ShellWidget::resizeEvent(event);
}

void DesktopView::paintEvent(QPaintEvent *)
{
    if (m_backdrop.isNull())
        m_backdrop = m_desktop->backdrop(size());
    QPainter painter(this);
    painter.drawImage(QPoint(), m_backdrop);
}

} // namespace bqs::shell
