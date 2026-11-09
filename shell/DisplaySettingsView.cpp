#include "shell/DisplaySettingsView.hpp"

#include <QCheckBox>
#include <QFormLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

namespace bqs::shell {

class DisplayLayout final : public QWidget
{
public:
    platform::DisplayManager::Configurations configurations;
    explicit DisplayLayout(QWidget *parent) : QWidget(parent) { setMinimumHeight(86); }
protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), palette().brush(QPalette::Base));
        QRect bounds;
        for (const auto &c : configurations) {
            if (c.enabled)
                bounds |= c.geometry();
        }
        if (bounds.isEmpty())
            return;
        const qreal scale = qMin((width() - 20.0) / bounds.width(), (height() - 16.0) / bounds.height());
        const QPointF origin((width() - bounds.width() * scale) / 2, (height() - bounds.height() * scale) / 2);
        for (qsizetype index = 0; index < configurations.size(); ++index) {
            const auto &c = configurations[index];
            if (!c.enabled)
                continue;
            QRectF screen(origin + QPointF(c.position - bounds.topLeft()) * scale, QSizeF(c.geometry().size()) * scale);
            screen.adjust(1, 1, -1, -1);
            painter.fillRect(screen, palette().brush(c.primary ? QPalette::Highlight : QPalette::Button));
            painter.setPen(palette().color(QPalette::Mid));
            painter.drawRect(screen);
            painter.setPen(palette().color(c.primary ? QPalette::HighlightedText : QPalette::ButtonText));
            painter.drawText(screen, Qt::AlignCenter, QString::number(index + 1) + (c.primary ? QStringLiteral(" ★") : QString()));
        }
    }
};

DisplaySettingsView::DisplaySettingsView(platform::DisplayManager *manager)
    : m_manager(manager)
{
    setObjectName(QStringLiteral("displaySettings"));
    setAutoFillBackground(true);
    auto *root = new QVBoxLayout(this);
    auto *header = new QHBoxLayout;
    auto *title = new QLabel(tr("Displays"), this);
    QFont font = title->font();
    font.setBold(true);
    title->setFont(font);
    auto *close = new QPushButton(tr("Close"), this);
    close->setObjectName(QStringLiteral("closeDisplays"));
    header->addWidget(title);
    header->addStretch();
    header->addWidget(close);
    root->addLayout(header);
    connect(close, &QPushButton::clicked, this, &DisplaySettingsView::closeRequested);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    m_editor = new QWidget;
    auto *editor = new QVBoxLayout(m_editor);
    editor->setContentsMargins(0, 0, 0, 0);
    m_layout = new DisplayLayout(m_editor);
    editor->addWidget(m_layout);
    auto *arrange = new QPushButton(tr("Arrange left to right"), m_editor);
    arrange->setObjectName(QStringLiteral("arrangeDisplays"));
    editor->addWidget(arrange, 0, Qt::AlignRight);
    m_information = new QLabel(m_editor);
    m_information->setWordWrap(true);
    editor->addWidget(m_information);
    auto *body = new QHBoxLayout;
    m_displays = new QListWidget(m_editor);
    m_displays->setObjectName(QStringLiteral("displayList"));
    m_displays->setAccessibleName(tr("Connected displays"));
    m_displays->setMaximumWidth(165);
    body->addWidget(m_displays);
    auto *options = new QVBoxLayout;
    auto *checks = new QHBoxLayout;
    m_enabled = new QCheckBox(tr("Enabled"), m_editor);
    m_enabled->setObjectName(QStringLiteral("displayEnabled"));
    m_primary = new QCheckBox(tr("Primary display"), m_editor);
    m_primary->setObjectName(QStringLiteral("displayPrimary"));
    checks->addWidget(m_enabled);
    checks->addWidget(m_primary);
    options->addLayout(checks);
    auto *modes = new QHBoxLayout;
    const auto addList = [&](const QString &label, const QString &name) {
        auto *column = new QVBoxLayout;
        auto *list = new QListWidget(m_editor);
        list->setObjectName(name);
        list->setAccessibleName(label);
        list->setMinimumHeight(90);
        list->setMaximumHeight(126);
        auto *text = new QLabel(label, m_editor);
        text->setBuddy(list);
        column->addWidget(text);
        column->addWidget(list);
        modes->addLayout(column);
        return list;
    };
    m_resolutions = addList(tr("&Resolution"), QStringLiteral("displayResolution"));
    m_rates = addList(tr("&Refresh rate"), QStringLiteral("displayRefresh"));
    options->addLayout(modes);
    auto *form = new QFormLayout;
    m_dpi = new QSpinBox(m_editor);
    m_dpi->setObjectName(QStringLiteral("displayDpi"));
    m_dpi->setRange(96, 384);
    m_dpi->setSingleStep(24);
    m_dpi->setSuffix(tr(" DPI"));
    m_dpi->setToolTip(tr("96 DPI is 100% UI scale; 144 DPI is 150%; 192 DPI is 200%."));
    form->addRow(tr("&UI scale / DPI:"), m_dpi);
    auto *positions = new QHBoxLayout;
    m_x = new QSpinBox(m_editor);
    m_y = new QSpinBox(m_editor);
    m_x->setObjectName(QStringLiteral("displayX"));
    m_y->setObjectName(QStringLiteral("displayY"));
    for (auto *spin : {m_x, m_y})
        spin->setRange(-32768, 32768);
    m_x->setPrefix(tr("X: "));
    m_y->setPrefix(tr("Y: "));
    m_x->setAccessibleName(tr("Horizontal display position"));
    m_y->setAccessibleName(tr("Vertical display position"));
    positions->addWidget(m_x);
    positions->addWidget(m_y);
    form->addRow(tr("Position:"), positions);
    options->addLayout(form);
    auto *hint = new QLabel(tr("Positions use logical pixels. The primary display contains the Deskbar.\n"
                              "UI DPI scales text and controls; the monitor's physical DPI comes from its reported size."), m_editor);
    hint->setWordWrap(true);
    options->addWidget(hint);
    options->addStretch();
    body->addLayout(options, 1);
    editor->addLayout(body);
    scroll->setWidget(m_editor);
    root->addWidget(scroll, 1);
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("displayStatus"));
    m_status->setWordWrap(true);
    root->addWidget(m_status);
    auto *buttons = new QHBoxLayout;
    buttons->addStretch();
    m_revert = new QPushButton(tr("Revert"), this);
    m_keep = new QPushButton(tr("Keep changes"), this);
    m_apply = new QPushButton(tr("Apply"), this);
    m_revert->setObjectName(QStringLiteral("revertDisplays"));
    m_keep->setObjectName(QStringLiteral("keepDisplays"));
    m_apply->setObjectName(QStringLiteral("applyDisplays"));
    for (auto *button : {m_revert, m_keep, m_apply})
        buttons->addWidget(button);
    root->addLayout(buttons);

    connect(m_displays, &QListWidget::currentRowChanged, this, &DisplaySettingsView::selectDisplay);
    connect(m_resolutions, &QListWidget::currentRowChanged, this, [this] { populateRates(); store(); });
    connect(m_rates, &QListWidget::currentRowChanged, this, &DisplaySettingsView::store);
    for (auto *spin : {m_dpi, m_x, m_y})
        connect(spin, &QSpinBox::valueChanged, this, &DisplaySettingsView::store);
    connect(m_enabled, &QCheckBox::toggled, this, &DisplaySettingsView::store);
    connect(m_primary, &QCheckBox::toggled, this, &DisplaySettingsView::store);
    connect(arrange, &QPushButton::clicked, this, [this] {
        int x = 0;
        for (auto &c : m_draft) {
            if (c.enabled) {
                c.position = {x, 0};
                x += c.geometry().width();
            }
        }
        selectDisplay();
    });
    connect(m_apply, &QPushButton::clicked, this, [this] {
        QString error;
        if (!m_manager->preview(m_draft, &error))
            m_status->setText(error);
    });
    connect(m_keep, &QPushButton::clicked, this, [this] {
        QString error;
        if (!m_manager->confirm(&error))
            m_status->setText(error);
    });
    connect(m_revert, &QPushButton::clicked, this, [this] {
        QString error;
        if (!m_manager->revert(&error))
            m_status->setText(error);
    });
    connect(m_manager, &platform::DisplayManager::changed, this, &DisplaySettingsView::refresh);
    connect(m_manager, &platform::DisplayManager::previewChanged, this, [this] {
        updatePreview();
        if (m_manager->previewPending())
            m_keep->setFocus(Qt::OtherFocusReason);
    });
    connect(m_manager, &platform::DisplayManager::recoveryFailed, m_status, &QLabel::setText);
    auto *timer = new QTimer(this);
    timer->setInterval(250);
    connect(timer, &QTimer::timeout, this, [this] {
        if (isVisible() && m_manager->previewPending())
            updatePreview();
    });
    timer->start();
    refresh();
}

void DisplaySettingsView::refresh()
{
    m_updating = true;
    const int selected = qMax(0, m_displays->currentRow());
    m_draft = m_manager->configurations();
    m_displays->clear();
    for (const auto &display : m_manager->displays()) {
        m_displays->addItem(tr("%1. %2").arg(m_displays->count() + 1).arg(display.configuration.id));
        m_displays->item(m_displays->count() - 1)->setToolTip(display.description);
    }
    m_displays->setCurrentRow(qMin(selected, m_displays->count() - 1));
    m_updating = false;
    selectDisplay();
    updatePreview();
}

void DisplaySettingsView::selectDisplay()
{
    const int index = m_displays->currentRow();
    if (m_updating || index < 0 || index >= m_draft.size())
        return;
    m_updating = true;
    const auto &c = m_draft[index];
    const auto &display = m_manager->displays()[index];
    if (display.resizable) {
        m_information->setText(tr("Nested display: resolution resizes its window. The host controls physical refresh."));
    } else if (display.physicalSize.width() > 0 && display.physicalSize.height() > 0) {
        m_information->setText(tr("%1 · Physical DPI: %2 × %3")
                .arg(display.description)
                .arg(c.mode.size().width() * 25.4 / display.physicalSize.width(), 0, 'f', 0)
                .arg(c.mode.size().height() * 25.4 / display.physicalSize.height(), 0, 'f', 0));
    } else {
        m_information->setText(display.description);
    }
    m_enabled->setChecked(c.enabled);
    m_primary->setChecked(c.primary);
    m_dpi->setValue(c.dpi);
    m_x->setValue(c.position.x());
    m_y->setValue(c.position.y());
    m_resolutions->clear();
    QList<QSize> sizes;
    for (const auto &mode : m_manager->displays()[index].modes) {
        if (!sizes.contains(mode.size()))
            sizes.append(mode.size());
    }
    std::sort(sizes.begin(), sizes.end(), [](const QSize &a, const QSize &b) {
        return a.width() * a.height() > b.width() * b.height();
    });
    for (const QSize &size : sizes) {
        auto *item = new QListWidgetItem(tr("%1 × %2").arg(size.width()).arg(size.height()), m_resolutions);
        item->setData(Qt::UserRole, size);
    }
    m_resolutions->setCurrentRow(sizes.indexOf(c.mode.size()));
    m_updating = false;
    populateRates();
    m_layout->configurations = m_draft;
    m_layout->update();
}

void DisplaySettingsView::populateRates()
{
    const int index = m_displays->currentRow();
    if (m_updating || index < 0 || !m_resolutions->currentItem())
        return;
    m_updating = true;
    const QSize size = m_resolutions->currentItem()->data(Qt::UserRole).toSize();
    m_rates->clear();
    for (const auto &mode : m_manager->displays()[index].modes) {
        if (mode.size() != size)
            continue;
        auto *item = new QListWidgetItem(tr("%1 Hz").arg(mode.refreshRate() / 1000.0, 0, 'f', 2), m_rates);
        item->setData(Qt::UserRole, mode.refreshRate());
        if (mode == m_draft[index].mode)
            m_rates->setCurrentItem(item);
    }
    if (!m_rates->currentItem())
        m_rates->setCurrentRow(0);
    m_updating = false;
}

void DisplaySettingsView::store()
{
    const int index = m_displays->currentRow();
    if (m_updating || index < 0 || !m_resolutions->currentItem() || !m_rates->currentItem())
        return;
    auto &c = m_draft[index];
    c.mode = QWaylandOutputMode(m_resolutions->currentItem()->data(Qt::UserRole).toSize(),
                               m_rates->currentItem()->data(Qt::UserRole).toInt());
    c.position = {m_x->value(), m_y->value()};
    c.dpi = m_dpi->value();
    c.enabled = m_enabled->isChecked();
    c.primary = m_primary->isChecked() && c.enabled;
    if (c.primary) {
        for (int i = 0; i < m_draft.size(); ++i) {
            if (i != index)
                m_draft[i].primary = false;
        }
    }
    if (std::none_of(m_draft.cbegin(), m_draft.cend(), [](const auto &d) { return d.primary; })) {
        for (auto &d : m_draft) {
            if (d.enabled) {
                d.primary = true;
                break;
            }
        }
    }
    m_updating = true;
    m_primary->setChecked(c.primary);
    m_updating = false;
    m_layout->configurations = m_draft;
    m_layout->update();
}

void DisplaySettingsView::updatePreview()
{
    const bool pending = m_manager->previewPending();
    m_editor->setEnabled(!pending);
    m_apply->setVisible(!pending);
    m_keep->setVisible(pending);
    m_revert->setVisible(pending);
    m_status->setText(pending ? tr("Keep these display settings? Reverting in %1 seconds.").arg(m_manager->secondsRemaining())
                             : tr("Changes are saved only after you choose Keep changes."));
}

void DisplaySettingsView::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), palette().brush(QPalette::Window));
    painter.setPen(palette().color(QPalette::Mid));
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
}

} // namespace bqs::shell
