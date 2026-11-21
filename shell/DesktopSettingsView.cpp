#include "shell/DesktopSettingsView.hpp"

#include "decorations/BeLook.hpp"
#include "shell/Desktop.hpp"
#include "shell/Session.hpp"
#include "shell/applications/ApplicationIcon.hpp"

#include <QCheckBox>
#include <QButtonGroup>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QKeyEvent>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QStackedWidget>
#include <QStyle>
#include <QVBoxLayout>

namespace bqs::shell {
namespace {

class DesktopTitleBar final : public QWidget
{
public:
    explicit DesktopTitleBar(DesktopSettingsView *owner) : QWidget(owner), m_owner(owner)
    {
        setObjectName(QStringLiteral("desktopTitleBar"));
        setCursor(Qt::SizeAllCursor);
        setFixedHeight(qMax(26, fontMetrics().height() + 8));
        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(5, 3, 8, 3);
        auto *close = new QPushButton(this);
        close->setObjectName(QStringLiteral("closeDesktopTitleBar"));
        close->setAccessibleName(DesktopSettingsView::tr("Close Desktop settings"));
        close->setIcon(style()->standardIcon(QStyle::SP_TitleBarCloseButton));
        close->setIconSize({12, 12});
        close->setFixedSize(18, 18);
        close->setCursor(Qt::ArrowCursor);
        layout->addWidget(close);
        layout->addStretch();
        connect(close, &QPushButton::clicked, owner, &DesktopSettingsView::closeRequested);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        look::paintBevel(&painter, rect(), look::activeTab(), false);
        QFont titleFont = font();
        titleFont.setBold(true);
        painter.setFont(titleFont);
        painter.setPen(look::text());
        painter.drawText(rect().adjusted(31, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft,
                         DesktopSettingsView::tr("Desktop"));
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) return;
        m_dragging = true;
        emit m_owner->dragStarted(event->globalPosition().toPoint());
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_dragging)
            emit m_owner->dragMoved(event->globalPosition().toPoint());
    }

    void mouseReleaseEvent(QMouseEvent *) override { m_dragging = false; }
    void hideEvent(QHideEvent *event) override { m_dragging = false; QWidget::hideEvent(event); }

private:
    DesktopSettingsView *m_owner;
    bool m_dragging = false;
};

/*!
 * A file list that opens on double-click or Enter only.
 *
 * QListWidget::itemActivated also fires on a single click when the platform
 * theme asks for single-click activation (Plasma does), which would open an
 * image while the user is only selecting it.
 */
class ChooserList final : public QListWidget
{
    Q_OBJECT
public:
    explicit ChooserList(QWidget *parent) : QListWidget(parent)
    {
        connect(this, &QListWidget::itemDoubleClicked, this, &ChooserList::chosen);
    }

Q_SIGNALS:
    void chosen(QListWidgetItem *item);

protected:
    void keyPressEvent(QKeyEvent *event) override
    {
        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && currentItem()) {
            emit chosen(currentItem());
            return;
        }
        QListWidget::keyPressEvent(event);
    }
};

} // namespace

DesktopSettingsView::DesktopSettingsView(Desktop *desktop, Session *session)
    : m_desktop(desktop), m_session(session)
{
    setObjectName(QStringLiteral("desktopSettings"));
    auto *root = new QVBoxLayout(this);
    root->addWidget(new DesktopTitleBar(this));
    m_pages = new QStackedWidget(this);
    root->addWidget(m_pages, 1);
    auto *page = new QWidget(m_pages);
    m_pages->addWidget(page);
    auto *layout = new QVBoxLayout(page);
    auto *form = new QFormLayout;
    m_color = new QLineEdit(page);
    m_color->setObjectName(QStringLiteral("desktopColor"));
    m_color->setPlaceholderText(QStringLiteral("#336699"));
    form->addRow(tr("&Background color:"), m_color);
    auto *swatches = new QHBoxLayout;
    for (const QColor &color : {look::desktop(), QColor("#25364a"), QColor("#42684b"), QColor("#303030"), QColor("#e1d8c7")}) {
        auto *button = new QPushButton(color.name(), page);
        button->setAccessibleName(tr("Use background color %1").arg(color.name()));
        swatches->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, color] { m_color->setText(color.name()); });
    }
    form->addRow(swatches);
    auto *imageRow = new QHBoxLayout;
    m_image = new QLineEdit(page);
    m_image->setObjectName(QStringLiteral("desktopImage"));
    m_image->setAccessibleName(tr("Wallpaper image path"));
    auto *browse = new QPushButton(tr("&Browse…"), page);
    auto *clear = new QPushButton(tr("Clear"), page);
    imageRow->addWidget(m_image, 1);
    imageRow->addWidget(browse);
    imageRow->addWidget(clear);
    form->addRow(tr("Image:"), imageRow);
    m_mode = new QButtonGroup(this);
    m_mode->setObjectName(QStringLiteral("desktopImageMode"));
    auto *modes = new QHBoxLayout;
    const QStringList placements = {tr("Centered"), tr("Stretched"), tr("Fit (keep proportions)")};
    for (int i = 0; i < placements.size(); ++i) {
        auto *radio = new QRadioButton(placements[i], page);
        m_mode->addButton(radio, i);
        modes->addWidget(radio);
    }
    form->addRow(tr("Image placement:"), modes);
    m_icons = new QCheckBox(tr("Show &desktop icons"), page);
    m_icons->setObjectName(QStringLiteral("desktopIcons"));
    form->addRow(m_icons);
    auto *shortcutRow = new QHBoxLayout;
    m_applications = new QListWidget(page);
    m_applications->setAccessibleName(tr("Application for desktop shortcut"));
    m_applications->setMaximumHeight(86);
    auto *add = new QPushButton(tr("Add shortcut"), page);
    shortcutRow->addWidget(m_applications, 1);
    shortcutRow->addWidget(add);
    form->addRow(tr("Application:"), shortcutRow);
    layout->addLayout(form);
    auto *help = new QLabel(tr("Icons show Home and files in your Desktop folder. Double-click or press Enter to open.\nSuper+D hides and restores windows."), page);
    help->setWordWrap(true);
    layout->addWidget(help);
    m_preview = new QLabel(page);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setAccessibleName(tr("Current desktop preview"));
    layout->addWidget(m_preview, 1);
    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    m_status->setObjectName(QStringLiteral("desktopStatus"));
    root->addWidget(m_status);
    auto *buttons = new QHBoxLayout;
    auto *defaults = new QPushButton(tr("Defaults"), this);
    auto *close = new QPushButton(tr("&Close"), this);
    auto *apply = new QPushButton(tr("&Apply"), this);
    apply->setObjectName(QStringLiteral("applyDesktop"));
    buttons->addWidget(defaults);
    buttons->addStretch();
    buttons->addWidget(close);
    buttons->addWidget(apply);
    root->addLayout(buttons);
    connect(clear, &QPushButton::clicked, m_image, &QLineEdit::clear);
    connect(close, &QPushButton::clicked, this, &DesktopSettingsView::closeRequested);
    connect(defaults, &QPushButton::clicked, this, [this] {
        m_color->setText(look::desktop().name());
        m_image->clear();
        m_mode->button(0)->setChecked(true);
        m_icons->setChecked(true);
    });
    connect(apply, &QPushButton::clicked, this, [this] {
        Desktop::Options options{QColor(m_color->text().trimmed()), m_image->text().trimmed(),
                                 Desktop::Mode(m_mode->checkedId()), m_icons->isChecked()};
        QString error;
        m_status->setText(m_desktop->apply(options, &error) ? tr("Desktop settings saved.") : error);
        updatePreview();
    });
    connect(add, &QPushButton::clicked, this, [this] {
        if (!m_applications->currentItem())
            return;
        const QString id = m_applications->currentItem()->data(Qt::UserRole).toString();
        for (const auto &application : m_session->applications()) {
            if (application.id != id)
                continue;
            QString error;
            m_status->setText(m_desktop->addShortcut(application, &error) ? tr("Shortcut added to Desktop.") : error);
            break;
        }
    });
    connect(browse, &QPushButton::clicked, this, [this] {
        // Keep navigation inside this composited layer. Native dialogs and
        // combo-box popups create separate platform windows with no shell input.
        auto *picker = new QWidget(m_pages);
        picker->setObjectName(QStringLiteral("wallpaperChooser"));
        auto *layout = new QVBoxLayout(picker);
        auto *path = new QLineEdit(picker);
        path->setAccessibleName(tr("Folder or image path"));
        layout->addWidget(new QLabel(tr("Choose an image (PNG, JPEG, BMP, WebP)"), picker));
        layout->addWidget(path);
        auto *files = new ChooserList(picker);
        files->setAccessibleName(tr("Folders and images"));
        layout->addWidget(files, 1);
        const auto navigate = [path, files](const QString &directory) {
            const QDir dir(directory);
            path->setText(dir.absolutePath());
            files->clear();
            for (const auto &file : dir.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDot, QDir::DirsFirst | QDir::Name)) {
                auto *item = new QListWidgetItem(file.isDir() ? file.fileName() + QLatin1Char('/') : file.fileName(), files);
                item->setData(Qt::UserRole, file.absoluteFilePath());
            }
            files->setCurrentRow(0);
        };
        const auto dismiss = [this, picker] {
            m_pages->setCurrentIndex(0);
            m_pages->removeWidget(picker);
            picker->deleteLater();
            m_image->setFocus();
        };
        const auto choose = [this, navigate, dismiss](const QString &name) {
            if (QFileInfo(name).isDir())
                navigate(name);
            else if (QFileInfo(name).isFile()) {
                m_image->setText(QFileInfo(name).absoluteFilePath());
                dismiss();
            }
        };
        connect(files, &ChooserList::chosen, picker, [choose](QListWidgetItem *item) {
            choose(item->data(Qt::UserRole).toString());
        });
        connect(path, &QLineEdit::returnPressed, picker, [path, choose] { choose(path->text()); });
        auto *buttons = new QHBoxLayout;
        auto *home = new QPushButton(tr("Home"), picker);
        auto *cancel = new QPushButton(tr("Cancel"), picker);
        auto *open = new QPushButton(tr("Open"), picker);
        buttons->addWidget(home);
        buttons->addStretch();
        buttons->addWidget(cancel);
        buttons->addWidget(open);
        layout->addLayout(buttons);
        connect(home, &QPushButton::clicked, picker, [navigate] { navigate(QDir::homePath()); });
        connect(cancel, &QPushButton::clicked, picker, dismiss);
        connect(open, &QPushButton::clicked, picker, [files, choose] {
            if (files->currentItem())
                choose(files->currentItem()->data(Qt::UserRole).toString());
        });
        navigate(m_image->text().isEmpty() ? QDir::homePath() : QFileInfo(m_image->text()).absolutePath());
        m_pages->addWidget(picker);
        m_pages->setCurrentWidget(picker);
        files->setFocus();
    });
    refresh();
}

void DesktopSettingsView::escape()
{
    if (m_pages->currentIndex() != 0) {
        QWidget *picker = m_pages->currentWidget();
        m_pages->setCurrentIndex(0);
        m_pages->removeWidget(picker);
        picker->deleteLater();
        return;
    }
    emit closeRequested();
}

void DesktopSettingsView::refresh()
{
    if (m_pages->currentIndex() != 0)
        escape();
    const auto &options = m_desktop->options();
    m_color->setText(options.color.name());
    m_image->setText(options.image);
    m_mode->button(int(options.mode))->setChecked(true);
    m_icons->setChecked(options.icons);
    m_applications->clear();
    for (const auto &application : m_session->applications()) {
        auto *item = new QListWidgetItem(applicationIcon(application.icon), application.name, m_applications);
        item->setData(Qt::UserRole, application.id);
    }
    m_applications->setCurrentRow(0);
    m_status->clear();
    updatePreview();
}

void DesktopSettingsView::updatePreview()
{
    m_preview->setPixmap(QPixmap::fromImage(m_desktop->backdrop({200, 110})));
}

void DesktopSettingsView::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    look::paintBevel(&painter, rect(), look::panel(), false);
}

} // namespace bqs::shell

#include "DesktopSettingsView.moc"
