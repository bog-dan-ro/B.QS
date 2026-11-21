#include "apps/backgrounds/BackgroundsWindow.hpp"

#include "apps/backgrounds/DesktopBackend.hpp"
#include "apps/common/PreferencesApplication.hpp"
#include "decorations/BeLook.hpp"
#include "shell/applications/ApplicationIcon.hpp"
#include "shell/applications/ApplicationRegistry.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDirIterator>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QImageReader>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

namespace bqs::preferences {
namespace {

constexpr int kPreviewWidth = 240;
const QString kOtherImage = QStringLiteral("bqs:other-image");

const QStringList &imageSuffixes()
{
    static const QStringList suffixes = {QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
                                         QStringLiteral("webp"), QStringLiteral("bmp")};
    return suffixes;
}

//! A KDE wallpaper package names itself by its folder, not by its file names.
QString wallpaperName(const QFileInfo &file)
{
    const QString path = file.absoluteFilePath();
    const int contents = path.indexOf(QLatin1String("/contents/images"));
    if (contents > 0)
        return QFileInfo(path.left(contents)).fileName();
    return file.completeBaseName();
}

QString themeDisplayName(const QString &theme)
{
    for (const QString &path : QIcon::themeSearchPaths()) {
        const QString index = QDir(path).filePath(theme + QStringLiteral("/index.theme"));
        if (!QFileInfo::exists(index))
            continue;
        QSettings file(index, QSettings::IniFormat);
        const QString name = file.value(QStringLiteral("Icon Theme/Name")).toString();
        return name.isEmpty() ? theme : name;
    }
    return theme;
}

} // namespace

QStringList BackgroundsWindow::wallpaperFolders()
{
    QStringList folders;
    for (const QString &data : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation)) {
        folders << QDir(data).filePath(QStringLiteral("backgrounds"))
                << QDir(data).filePath(QStringLiteral("wallpapers"));
    }
    folders << QStringLiteral("/usr/share/images/desktop-base");
    return folders;
}

BackgroundsWindow::BackgroundsWindow(DesktopBackend *backend, QWidget *parent)
    : QWidget(parent), m_backend(backend)
{
    setWindowTitle(tr("Backgrounds"));
    setWindowIcon(shell::themedIcon({QStringLiteral("preferences-desktop-wallpaper")}));
    auto *root = new QVBoxLayout(this);

    auto *top = new QHBoxLayout;
    auto *previewBox = new QGroupBox(tr("Preview"), this);
    auto *previewLayout = new QVBoxLayout(previewBox);
    m_preview = new QLabel(previewBox);
    m_preview->setObjectName(QStringLiteral("backgroundsPreview"));
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setMinimumSize(kPreviewWidth + 16, 150);
    previewLayout->addWidget(m_preview, 1);
    top->addWidget(previewBox);

    auto *controls = new QGroupBox(this);
    auto *form = new QFormLayout(controls);
    m_image = new QComboBox(controls);
    m_image->setObjectName(QStringLiteral("backgroundsImage"));
    form->addRow(tr("&Image:"), m_image);
    m_placement = new QComboBox(controls);
    m_placement->setObjectName(QStringLiteral("backgroundsPlacement"));
    m_placement->addItem(tr("Centered"), int(settings::Placement::Centered));
    m_placement->addItem(tr("Stretched"), int(settings::Placement::Stretched));
    m_placement->addItem(tr("Scale to fit"), int(settings::Placement::Fit));
    form->addRow(tr("&Placement:"), m_placement);
    m_outline = new QCheckBox(tr("Icon label &outline"), controls);
    m_outline->setObjectName(QStringLiteral("backgroundsOutline"));
    form->addRow(m_outline);
    m_icons = new QCheckBox(tr("Show desktop &icons"), controls);
    m_icons->setObjectName(QStringLiteral("backgroundsIcons"));
    form->addRow(m_icons);
    m_iconTheme = new QComboBox(controls);
    m_iconTheme->setObjectName(QStringLiteral("backgroundsIconTheme"));
    m_iconTheme->addItem(tr("Default"), QString());
    for (const QString &theme : shell::installedIconThemes())
        m_iconTheme->addItem(themeDisplayName(theme), theme);
    form->addRow(tr("Icon &theme:"), m_iconTheme);

    // Haiku sets the colour with three channel sliders.
    auto *colour = new QHBoxLayout;
    auto *channels = new QFormLayout;
    const QStringList channelNames = {tr("Red:"), tr("Green:"), tr("Blue:")};
    for (int i = 0; i < 3; ++i) {
        auto *row = new QHBoxLayout;
        m_channels[i] = new QSlider(Qt::Horizontal, controls);
        m_channels[i]->setRange(0, 255);
        m_channels[i]->setMinimumWidth(128);
        m_channelValues[i] = new QSpinBox(controls);
        m_channelValues[i]->setRange(0, 255);
        m_channelValues[i]->setObjectName(QStringLiteral("backgroundsChannel%1").arg(i));
        fitSpinBox(m_channelValues[i]);
        row->addWidget(m_channels[i], 1);
        row->addWidget(m_channelValues[i]);
        channels->addRow(channelNames[i], row);
        connect(m_channels[i], &QSlider::valueChanged, m_channelValues[i], &QSpinBox::setValue);
        connect(m_channelValues[i], &QSpinBox::valueChanged, m_channels[i], &QSlider::setValue);
        connect(m_channelValues[i], &QSpinBox::valueChanged, this, [this] {
            if (!m_loading)
                updatePreview();
        });
    }
    colour->addLayout(channels, 1);
    m_swatch = new QLabel(controls);
    m_swatch->setFixedSize(32, 32);
    m_swatch->setFrameShape(QFrame::Box);
    m_swatch->setAutoFillBackground(true);
    colour->addWidget(m_swatch, 0, Qt::AlignTop);
    form->addRow(tr("Color:"), colour);
    top->addWidget(controls, 1);
    root->addLayout(top, 1);

    auto *shortcuts = new QGroupBox(tr("Desktop shortcut"), this);
    auto *shortcutRow = new QHBoxLayout(shortcuts);
    m_applications = new QComboBox(shortcuts);
    m_applications->setObjectName(QStringLiteral("backgroundsApplications"));
    m_applications->setAccessibleName(tr("Application to put on the desktop"));
    m_applications->setMinimumContentsLength(24);
    m_addShortcut = new QPushButton(tr("Add to &Desktop"), shortcuts);
    m_addShortcut->setObjectName(QStringLiteral("backgroundsAddShortcut"));
    shortcutRow->addWidget(m_applications, 1);
    shortcutRow->addWidget(m_addShortcut);
    root->addWidget(shortcuts);

    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("backgroundsStatus"));
    m_status->setWordWrap(true);
    root->addWidget(m_status);

    auto *buttons = new QHBoxLayout;
    auto *defaults = new QPushButton(tr("De&faults"), this);
    m_revert = new QPushButton(tr("&Revert"), this);
    m_revert->setObjectName(QStringLiteral("backgroundsRevert"));
    m_apply = new QPushButton(tr("&Apply"), this);
    m_apply->setObjectName(QStringLiteral("backgroundsApply"));
    m_apply->setDefault(true);
    buttons->addWidget(defaults);
    buttons->addWidget(m_revert);
    buttons->addStretch(1);
    buttons->addWidget(m_apply);
    root->addLayout(buttons);

    const auto changed = [this] {
        if (!m_loading)
            updatePreview();
    };
    connect(m_image, &QComboBox::activated, this, [this](int index) {
        if (m_image->itemData(index).toString() == kOtherImage)
            chooseImage();
        else
            updatePreview();
    });
    connect(m_placement, &QComboBox::currentIndexChanged, this, changed);
    connect(m_outline, &QCheckBox::toggled, this, changed);
    connect(m_icons, &QCheckBox::toggled, this, changed);
    connect(m_iconTheme, &QComboBox::currentIndexChanged, this, changed);
    connect(defaults, &QPushButton::clicked, this, [this] {
        load(settings::DesktopSettings::defaults());
    });
    connect(m_revert, &QPushButton::clicked, this, [this] {
        m_status->clear();
        load(m_applied);
    });
    connect(m_apply, &QPushButton::clicked, this, &BackgroundsWindow::apply);
    connect(m_addShortcut, &QPushButton::clicked, this, &BackgroundsWindow::addShortcut);
    connect(m_backend, &DesktopBackend::changed, this, [this] {
        // Someone else applied: follow, unless there are edits of our own.
        const bool edited = draft() != m_applied;
        m_applied = m_backend->settings();
        if (!edited)
            load(m_applied);
        updateButtons();
    });

    m_screenSize = m_backend->screenSize();
    m_wallpapers = installedWallpapers(m_screenSize);
    m_applied = m_backend->settings();
    load(m_applied);
    if (!m_backend->isConnected())
        m_status->setText(tr("B.QS is not running; changes take effect when it starts."));
    // Reading every installed application is not free on the blade; the
    // window comes first.
    QTimer::singleShot(0, this, &BackgroundsWindow::loadApplications);
}

settings::DesktopSettings BackgroundsWindow::draft() const
{
    settings::DesktopSettings settings = m_applied;
    settings.color = QColor(m_channelValues[0]->value(), m_channelValues[1]->value(), m_channelValues[2]->value());
    const QString image = m_image->currentData().toString();
    settings.image = image == kOtherImage ? QString() : image;
    settings.placement = settings::Placement(m_placement->currentData().toInt());
    settings.iconLabelOutline = m_outline->isChecked();
    settings.icons = m_icons->isChecked();
    settings.iconTheme = m_iconTheme->currentData().toString();
    return settings;
}

void BackgroundsWindow::load(const settings::DesktopSettings &settings)
{
    m_loading = true;
    const QColor color = settings.color.isValid() ? settings.color : look::desktop();
    m_channelValues[0]->setValue(color.red());
    m_channelValues[1]->setValue(color.green());
    m_channelValues[2]->setValue(color.blue());
    populateImages(settings.image);
    m_placement->setCurrentIndex(qMax(0, m_placement->findData(int(settings.placement))));
    m_outline->setChecked(settings.iconLabelOutline);
    m_icons->setChecked(settings.icons);
    int theme = m_iconTheme->findData(settings.iconTheme);
    if (theme < 0) {
        // A theme that is set but no longer installed stays visible as such.
        m_iconTheme->addItem(tr("%1 (not installed)").arg(settings.iconTheme), settings.iconTheme);
        theme = m_iconTheme->count() - 1;
    }
    m_iconTheme->setCurrentIndex(theme);
    m_loading = false;
    updatePreview();
}

QList<QPair<QString, QString>> BackgroundsWindow::installedWallpapers(const QSize &screen)
{
    // A wallpaper package carries one image per resolution, named "WxH". Offer
    // one: the smallest that covers the screen, else the largest there is.
    const auto better = [&screen](const QFileInfo &candidate, const QFileInfo &current) {
        const auto size = [](const QFileInfo &file) {
            const QStringList parts = file.completeBaseName().split(QLatin1Char('x'));
            return parts.size() == 2 ? QSize(parts[0].toInt(), parts[1].toInt()) : QSize();
        };
        const QSize a = size(candidate), b = size(current);
        if (!a.isValid() || !b.isValid())
            return false;
        const bool aCovers = a.width() >= screen.width() && a.height() >= screen.height();
        const bool bCovers = b.width() >= screen.width() && b.height() >= screen.height();
        const qint64 aArea = qint64(a.width()) * a.height(), bArea = qint64(b.width()) * b.height();
        if (aCovers != bCovers)
            return aCovers;
        return aCovers ? aArea < bArea : aArea > bArea;
    };
    QHash<QString, QFileInfo> chosen;
    QStringList order;
    for (const QString &folder : wallpaperFolders()) {
        QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
        while (it.hasNext()) {
            const QFileInfo file(it.next());
            if (!imageSuffixes().contains(file.suffix().toLower()))
                continue;
            const QString name = wallpaperName(file);
            const auto existing = chosen.constFind(name);
            if (existing == chosen.cend()) {
                order.append(name);
                chosen.insert(name, file);
            } else if (better(file, *existing)) {
                chosen.insert(name, file);
            }
        }
    }
    QList<QPair<QString, QString>> found;
    for (const QString &name : std::as_const(order))
        found.append({name, chosen.value(name).absoluteFilePath()});
    std::sort(found.begin(), found.end(), [](const auto &a, const auto &b) {
        return QString::localeAwareCompare(a.first, b.first) < 0;
    });
    return found;
}

void BackgroundsWindow::populateImages(const QString &current)
{
    m_image->clear();
    m_image->addItem(tr("None"), QString());
    for (const auto &[name, path] : std::as_const(m_wallpapers))
        m_image->addItem(name, path);
    if (!current.isEmpty() && m_image->findData(current) < 0)
        m_image->addItem(QFileInfo(current).fileName(), current);
    m_image->insertSeparator(m_image->count());
    m_image->addItem(tr("Other…"), kOtherImage);
    m_image->setCurrentIndex(qMax(0, m_image->findData(current)));
}

void BackgroundsWindow::chooseImage()
{
    const QString previous = draft().image;
    const QString start = previous.isEmpty()
            ? QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)
            : QFileInfo(previous).absolutePath();
    QStringList patterns;
    for (const QString &suffix : imageSuffixes())
        patterns << QStringLiteral("*.") + suffix;
    // Qt's own dialog: it is a window of this client, decorated like any other.
    const QString path = QFileDialog::getOpenFileName(
            this, tr("Choose an image"), start,
            tr("Images (%1)").arg(patterns.join(QLatin1Char(' '))), nullptr, QFileDialog::DontUseNativeDialog);
    populateImages(path.isEmpty() ? previous : path);
    updatePreview();
}

QImage BackgroundsWindow::previewWallpaper(const QString &path, const QSize &screen, const QSize &preview)
{
    const QString key = QStringLiteral("%1@%2x%3").arg(path).arg(preview.width()).arg(screen.width());
    const auto cached = m_thumbnails.constFind(key);
    if (cached != m_thumbnails.cend())
        return *cached;
    // Decode at the preview's scale: JPEG does that cheaply, and a centred
    // image is then exactly as large, relative to the screen, as it will be.
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize size = reader.size();
    QImage image;
    if (size.isValid() && qint64(size.width()) * size.height() <= settings::kMaximumWallpaperPixels) {
        const qreal scale = qreal(preview.width()) / screen.width();
        reader.setScaledSize((QSizeF(size) * scale).toSize().expandedTo({1, 1}));
        image = reader.read();
    }
    m_thumbnails.insert(key, image);
    return image;
}

void BackgroundsWindow::updatePreview()
{
    const settings::DesktopSettings settings = draft();
    QPalette swatch = m_swatch->palette();
    swatch.setColor(QPalette::Window, settings.color);
    m_swatch->setPalette(swatch);

    const QSize screen = m_screenSize.isEmpty() ? QSize(1920, 1080) : m_screenSize;
    const QSize preview(kPreviewWidth, qMax(1, kPreviewWidth * screen.height() / screen.width()));
    const QImage wallpaper = settings.image.isEmpty() ? QImage() : previewWallpaper(settings.image, screen, preview);
    const QImage backdrop = settings::composeBackdrop(settings, wallpaper, preview);

    // A monitor: bevelled bezel around the backdrop, as Haiku draws it.
    QPixmap monitor(preview + QSize(12, 12));
    monitor.fill(Qt::transparent);
    QPainter painter(&monitor);
    look::paintBevel(&painter, monitor.rect(), look::panelMid(), false);
    painter.fillRect(monitor.rect().adjusted(4, 4, -4, -4), look::frameEdge());
    painter.drawImage(QPoint(6, 6), backdrop);
    painter.end();
    m_preview->setPixmap(monitor);
    updateButtons();
}

void BackgroundsWindow::updateButtons()
{
    const bool edited = draft() != m_applied;
    m_apply->setEnabled(edited);
    m_revert->setEnabled(edited);
}

void BackgroundsWindow::apply()
{
    const settings::DesktopSettings settings = draft();
    const QString error = m_backend->apply(settings);
    if (error.isEmpty())
        m_applied = settings;
    m_status->setText(error);
    updateButtons();
}

void BackgroundsWindow::loadApplications()
{
    m_registry = new shell::ApplicationRegistry(this);
    const auto fill = [this] {
        const QString selected = m_applications->currentData().toString();
        m_applications->clear();
        for (const auto &application : m_registry->visibleApplications())
            m_applications->addItem(shell::applicationIcon(application.icon), application.name, application.desktopFile);
        m_applications->setCurrentIndex(qMax(0, m_applications->findData(selected)));
        m_addShortcut->setEnabled(m_applications->count() > 0);
    };
    connect(m_registry, &shell::ApplicationRegistry::applicationsChanged, this, fill);
    fill();
}

void BackgroundsWindow::addShortcut()
{
    const QString desktopFile = m_applications->currentData().toString();
    QString error;
    if (settings::addDesktopShortcut(desktopFile, settings::desktopDirectory(), &error))
        m_status->setText(tr("%1 is on the desktop.").arg(m_applications->currentText()));
    else
        m_status->setText(error);
}

} // namespace bqs::preferences
