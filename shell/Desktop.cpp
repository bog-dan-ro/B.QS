#include "shell/Desktop.hpp"

#include "decorations/BeLook.hpp"
#include "shell/applications/ApplicationIcon.hpp"
#include "shell/applications/DesktopEntry.hpp"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QKeyEvent>
#include <QMimeDatabase>
#include <QPainter>
#include <QSettings>
#include <QStandardPaths>
#include <QStyle>
#include <QTextLayout>
#include <array>

namespace bqs::shell {
namespace {

enum class FileIconKind { Home, Folder, Document };

QIcon fallbackFileIcon(FileIconKind kind)
{
    // Make the small fallback bitmaps once, including without a desktop theme.
    static const auto icons = [] {
        std::array<QIcon, 3> result;
        for (int i = 0; i < 3; ++i) {
            QPixmap image(32, 32);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.setPen(look::frameLine());
            if (i == int(FileIconKind::Folder)) {
                painter.setBrush(look::activeTab());
                painter.drawPolygon(QPolygon({{3, 6}, {13, 6}, {16, 10}, {29, 10}, {29, 27}, {3, 27}}));
                painter.setPen(look::light(look::activeTab()));
                painter.drawLine(5, 12, 27, 12);
            } else if (i == int(FileIconKind::Home)) {
                painter.setBrush(look::panelBright());
                painter.drawRect(7, 14, 18, 15);
                painter.setBrush(look::activeTab());
                painter.drawPolygon(QPolygon({{3, 16}, {16, 4}, {29, 16}}));
                painter.fillRect(13, 20, 6, 9, look::desktop());
            } else {
                painter.setBrush(look::documentBackground());
                painter.drawPolygon(QPolygon({{7, 3}, {21, 3}, {27, 9}, {27, 29}, {7, 29}}));
                painter.drawPolyline(QPolygon({{21, 3}, {21, 9}, {27, 9}}));
                painter.setPen(look::dimmedText());
                for (int y : {14, 18, 22}) painter.drawLine(11, y, 23, y);
            }
            painter.end();
            result[i] = QIcon(image);
        }
        return result;
    }();
    return icons[int(kind)];
}

QIcon fileIcon(const QFileInfo &file, bool home = false)
{
    const auto kind = home ? FileIconKind::Home : file.isDir() ? FileIconKind::Folder : FileIconKind::Document;
    QIcon icon;
    if (home || file.isDir()) {
        icon = QIcon::fromTheme(home ? QStringLiteral("user-home") : QStringLiteral("folder"));
    } else {
        static const QMimeDatabase database;
        const auto mime = database.mimeTypeForFile(file, QMimeDatabase::MatchExtension);
        icon = QIcon::fromTheme(mime.iconName(), QIcon::fromTheme(mime.genericIconName()));
    }
    // A theme can name SVGs whose image plugin is absent. Check the pixels too.
    if (icon.pixmap(32, 32).isNull()) {
        const auto standard = home ? QStyle::SP_DirHomeIcon : file.isDir() ? QStyle::SP_DirIcon : QStyle::SP_FileIcon;
        icon = QApplication::style()->standardIcon(standard);
    }
    return icon.pixmap(32, 32).isNull() ? fallbackFileIcon(kind) : icon;
}

// Haiku's desktop: a 32 px icon, its label 4 px below it, and nothing behind
// the text. The column pitch leaves room for two lines of a long name.
constexpr int kIconSize = 32;
constexpr int kColumnWidth = 96;
constexpr int kLabelWidth = kColumnWidth - 8;
constexpr int kLabelGap = 4;
constexpr int kMargin = 12;

/*!
 * At most two lines that fit \a width: word-wrapped, with what does not fit
 * elided on the second. A name with no place to break - most file names - is
 * one line elided in the middle, the way Tracker truncates, so that both the
 * start and the extension stay readable.
 */
QStringList wrapLabel(const QString &text, const QFont &font, int width)
{
    const QFontMetrics metrics(font);
    if (metrics.horizontalAdvance(text) <= width)
        return {text};
    QTextLayout layout(text, font);
    QTextOption option;
    option.setWrapMode(QTextOption::WordWrap);
    layout.setTextOption(option);
    layout.beginLayout();
    QList<QTextLine> lines;
    for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
        line.setLineWidth(width);
        lines.append(line);
    }
    layout.endLayout();
    if (lines.isEmpty() || lines.first().naturalTextWidth() > width)
        return {metrics.elidedText(text, Qt::ElideMiddle, width)};
    const QString first = text.mid(lines.first().textStart(), lines.first().textLength()).trimmed();
    const QString rest = text.mid(lines.first().textStart() + lines.first().textLength()).trimmed();
    return {first, metrics.elidedText(rest, Qt::ElideMiddle, width)};
}

//! White text on a dark backdrop, black on a light one (ITU-R BT.601 luma).
QColor labelColor(const QImage &backdrop, const QRect &area, const QColor &fallback)
{
    qint64 luma = 0;
    qint64 samples = 0;
    const QRect clipped = area & backdrop.rect();
    for (int y = clipped.top(); y <= clipped.bottom(); y += 2) {
        for (int x = clipped.left(); x <= clipped.right(); x += 2) {
            const QRgb pixel = backdrop.pixel(x, y);
            luma += 299 * qRed(pixel) + 587 * qGreen(pixel) + 114 * qBlue(pixel);
            ++samples;
        }
    }
    const int mean = samples ? int(luma / samples / 1000)
                             : (299 * fallback.red() + 587 * fallback.green() + 114 * fallback.blue()) / 1000;
    return mean > 150 ? QColor(Qt::black) : QColor(Qt::white);
}

} // namespace

Desktop::Desktop(const QString &settingsFile, const QString &directory, QObject *parent)
    : QObject(parent),
      m_settingsFile(settingsFile.isEmpty()
          ? qEnvironmentVariable("BQS_DESKTOP_SETTINGS_FILE", QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/bqs/desktop.ini"))
          : settingsFile),
      m_directory(directory.isEmpty() ? qEnvironmentVariable("BQS_DESKTOP_DIRECTORY", QStandardPaths::writableLocation(QStandardPaths::DesktopLocation)) : directory)
{
    QSettings settings(m_settingsFile, QSettings::IniFormat);
    Options options;
    options.color = QColor(settings.value(QStringLiteral("color"), look::desktop().name()).toString());
    if (!options.color.isValid())
        options.color = look::desktop();
    options.image = settings.value(QStringLiteral("image")).toString();
    options.mode = Mode(qBound(0, settings.value(QStringLiteral("mode"), 0).toInt(), 2));
    options.icons = settings.value(QStringLiteral("icons"), true).toBool();
    m_options = options;
    if (!options.image.isEmpty()) {
        QImageReader reader(options.image);
        reader.setAutoTransform(true);
        const QSize size = reader.size();
        if (size.isValid() && qint64(size.width()) * size.height() <= 16 * 1024 * 1024)
            m_wallpaper = reader.read();
    }
    // Watch the parent as well: ~/Desktop may be created or replaced later.
    m_watcher.addPath(QFileInfo(m_directory).absolutePath());
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &Desktop::refreshIcons);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &Desktop::refreshIcons);
    refreshIcons();
}

bool Desktop::apply(const Options &options, QString *error)
{
    if (!options.color.isValid() || options.color.alpha() != 255
        || int(options.mode) < 0 || int(options.mode) > 2) {
        *error = tr("Enter an opaque color, for example #336699.");
        return false;
    }
    QImage image = m_wallpaper;
    if (options.image != m_options.image || (image.isNull() && !options.image.isEmpty())) {
        image = QImage();
        if (!options.image.isEmpty()) {
            QImageReader reader(options.image);
            reader.setAutoTransform(true);
            const QSize size = reader.size();
            if (!size.isValid() || qint64(size.width()) * size.height() > 16 * 1024 * 1024) {
                *error = tr("Choose an image with at most 16 million pixels.");
                return false;
            }
            image = reader.read();
            if (image.isNull()) {
                *error = tr("Could not read image: %1").arg(reader.errorString());
                return false;
            }
        }
    }
    QSettings settings(m_settingsFile, QSettings::IniFormat);
    settings.setValue(QStringLiteral("color"), options.color.name());
    settings.setValue(QStringLiteral("image"), options.image);
    settings.setValue(QStringLiteral("mode"), int(options.mode));
    settings.setValue(QStringLiteral("icons"), options.icons);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        *error = tr("Could not save desktop settings.");
        return false;
    }
    m_options = options;
    m_wallpaper = image;
    emit changed();
    return true;
}

bool Desktop::addShortcut(const ApplicationEntry &application, QString *error)
{
    if (!QDir().mkpath(m_directory)) {
        *error = tr("Could not create the Desktop folder.");
        return false;
    }
    const QString destination = QDir(m_directory).filePath(QFileInfo(application.desktopFile).fileName());
    if (application.desktopFile.isEmpty() || !QFile::copy(application.desktopFile, destination)) {
        *error = tr("Could not add shortcut. It may already exist.");
        return false;
    }
    refreshIcons();
    return true;
}

void Desktop::refreshIcons()
{
    m_icons = {{tr("Home"), fileIcon(QFileInfo(QDir::homePath()), true), QUrl::fromLocalFile(QDir::homePath()), {}}};
    if (!m_watcher.files().isEmpty())
        m_watcher.removePaths(m_watcher.files());
    if (QDir(m_directory).exists() && !m_watcher.directories().contains(m_directory))
        m_watcher.addPath(m_directory);
    // An unset Desktop location must not accidentally enumerate the process cwd.
    const auto files = m_directory.isEmpty() ? QFileInfoList()
        : QDir(m_directory).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::DirsFirst | QDir::Name | QDir::IgnoreCase | QDir::LocaleAware);
    for (const QFileInfo &file : files) {
        Icon icon;
        icon.name = file.fileName();
        icon.url = QUrl::fromLocalFile(file.absoluteFilePath());
        if (file.suffix() == QLatin1String("desktop") && file.isFile()) {
            auto result = DesktopEntry::read(file.absoluteFilePath(), file.fileName(),
                                            {QStringLiteral("BQS")}, DesktopEntry::currentLocaleCandidates());
            if (!result.application || result.hidden)
                continue;
            icon.application = result.application;
            icon.name = result.application->name;
            icon.icon = applicationIcon(result.application->icon);
            if (icon.icon.pixmap(32, 32).isNull())
                icon.icon = fileIcon(file);
            m_watcher.addPath(file.absoluteFilePath());
        } else {
            icon.icon = fileIcon(file);
        }
        m_icons.append(icon);
    }
    emit iconsChanged();
}

QImage Desktop::backdrop(const QSize &size, qreal ratio) const
{
    QImage image((QSizeF(size) * ratio).toSize(), QImage::Format_RGBA8888_Premultiplied);
    image.setDevicePixelRatio(ratio);
    image.fill(m_options.color);
    if (m_wallpaper.isNull())
        return image;
    QSize target = m_wallpaper.size();
    if (m_options.mode == Mode::Stretched)
        target = size;
    else if (m_options.mode == Mode::Fit)
        target.scale(size, Qt::KeepAspectRatio);
    const QRect rect(QPoint((size.width() - target.width()) / 2, (size.height() - target.height()) / 2), target);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.drawImage(rect, m_wallpaper);
    return image;
}

DesktopView::DesktopView(Desktop *desktop, bool primary) : m_desktop(desktop), m_primary(primary)
{
    setObjectName(QStringLiteral("desktop"));
    connect(desktop, &Desktop::changed, this, [this] {
        m_backdrop = QImage();
        m_selected = -1;
        layoutIcons();
        invalidate();
        update();
    });
    connect(desktop, &Desktop::iconsChanged, this, [this] {
        m_selected = -1;
        m_lastClicked = -1;
        layoutIcons();
        invalidate();
        update();
    });
    layoutIcons();
}

int DesktopView::rows() const
{
    const int pitch = kIconSize + kLabelGap + 2 * fontMetrics().lineSpacing() + 12;
    return qMax(1, (height() - 2 * kMargin + 12) / pitch);
}

void DesktopView::layoutIcons()
{
    m_cells.clear();
    if (!m_primary || !m_desktop->options().icons)
        return;
    const QFontMetrics metrics = fontMetrics();
    const int pitch = kIconSize + kLabelGap + 2 * metrics.lineSpacing() + 12;
    const int count = rows();
    for (int index = 0; index < m_desktop->icons().size(); ++index) {
        const QPoint origin(kMargin + (index / count) * kColumnWidth, kMargin + (index % count) * pitch);
        Cell cell;
        cell.icon = QRect(origin.x() + (kColumnWidth - kIconSize) / 2, origin.y(), kIconSize, kIconSize);
        cell.lines = wrapLabel(m_desktop->icons().at(index).name, font(), kLabelWidth);
        int width = 0;
        for (const QString &line : std::as_const(cell.lines))
            width = qMax(width, metrics.horizontalAdvance(line));
        // Two pixels either side for the inverted selection box.
        width += 4;
        cell.label = QRect(cell.icon.center().x() + 1 - (width + 1) / 2, cell.icon.bottom() + 1 + kLabelGap, width,
                           int(cell.lines.size()) * metrics.lineSpacing() + 1);
        m_cells.append(cell);
    }
}

QRect DesktopView::iconRect(int index) const
{
    if (index < 0 || index >= m_cells.size())
        return {};
    return m_cells.at(index).icon | m_cells.at(index).label;
}

void DesktopView::select(int index)
{
    if (m_selected == index)
        return;
    if (m_selected >= 0)
        update(iconRect(m_selected));
    m_selected = index;
    if (m_selected >= 0)
        update(iconRect(m_selected));
}

void DesktopView::press(const QPoint &position)
{
    int clicked = -1;
    if (m_primary && m_desktop->options().icons) {
        for (int i = 0; i < m_desktop->icons().size(); ++i) {
            if (iconRect(i).contains(position)) {
                clicked = i;
                break;
            }
        }
    }
    select(clicked);
    if (clicked >= 0 && clicked == m_lastClicked && m_clickTime.isValid()
        && m_clickTime.elapsed() <= QApplication::doubleClickInterval()) {
        m_lastClicked = -1;
        activateSelection();
    } else {
        m_lastClicked = clicked;
        m_clickTime.restart();
    }
}

bool DesktopView::handleKey(QKeyEvent *event)
{
    if (!m_primary || !m_desktop->options().icons || m_desktop->icons().isEmpty())
        return false;
    int next = m_selected;
    const int rows = this->rows();
    switch (event->key()) {
    case Qt::Key_Return: case Qt::Key_Enter: activateSelection(); return true;
    case Qt::Key_Down: ++next; break;
    case Qt::Key_Up: --next; break;
    case Qt::Key_Left: next -= rows; break;
    case Qt::Key_Right: next += rows; break;
    case Qt::Key_Home: next = 0; break;
    case Qt::Key_End: next = m_desktop->icons().size() - 1; break;
    case Qt::Key_Escape: select(-1); return true;
    default: return false;
    }
    select(qBound(0, next, int(m_desktop->icons().size()) - 1));
    return true;
}

void DesktopView::activateSelection()
{
    if (m_selected < 0 || m_selected >= m_desktop->icons().size())
        return;
    const auto icon = m_desktop->icons().at(m_selected);
    emit activated(icon.url, icon.application);
}

void DesktopView::resizeEvent(QResizeEvent *event)
{
    m_backdrop = QImage();
    layoutIcons();
    ShellWidget::resizeEvent(event);
}

void DesktopView::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    if (m_backdrop.isNull()) {
        if (!m_desktop->wallpaper().isNull()) {
            m_backdrop = m_desktop->backdrop(size());
        } else {
            m_backdrop = QImage(size(), QImage::Format_RGBA8888_Premultiplied);
            m_backdrop.fill(m_desktop->options().color);
        }
    }
    painter.drawImage(QPoint(), m_backdrop);
    if (m_cells.isEmpty())
        return;

    const QFontMetrics metrics = fontMetrics();
    for (int i = 0; i < m_cells.size() && i < m_desktop->icons().size(); ++i) {
        const Cell &cell = m_cells.at(i);
        if (!(cell.icon | cell.label).intersects(rect()))
            continue;
        const auto &icon = m_desktop->icons().at(i);
        const bool selected = i == m_selected;
        if (icon.icon.isNull()) {
            painter.fillRect(cell.icon.adjusted(3, 3, -3, -3), look::activeTab());
            painter.setPen(look::frameLine());
            painter.drawRect(cell.icon.adjusted(3, 3, -4, -4));
        } else {
            icon.icon.paint(&painter, cell.icon, Qt::AlignCenter, selected ? QIcon::Selected : QIcon::Normal);
        }
        // Tracker draws the name straight onto the desktop, in whichever of
        // black and white reads against it; a selected name is inverted.
        const QColor text = labelColor(m_backdrop, cell.label, m_desktop->options().color);
        const QColor back = text == Qt::white ? QColor(Qt::black) : QColor(Qt::white);
        if (selected)
            painter.fillRect(cell.label, text);
        painter.setPen(selected ? back : text);
        int y = cell.label.top();
        for (const QString &line : cell.lines) {
            painter.drawText(QRect(cell.label.left(), y, cell.label.width(), metrics.lineSpacing()),
                             Qt::AlignHCenter | Qt::AlignTop, line);
            y += metrics.lineSpacing();
        }
    }
}

} // namespace bqs::shell
