#include "apps/displays/DisplaysWindow.hpp"

#include "apps/common/PreferencesApplication.hpp"
#include "apps/displays/DisplaysBackend.hpp"
#include "decorations/BeLook.hpp"
#include "shell/applications/ApplicationIcon.hpp"

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

namespace bqs::preferences {

/*!
 * The displays as they are arranged, scaled to fit; click one to edit it.
 * The primary display is the one drawn with a Deskbar.
 */
class DisplayLayout final : public QWidget
{
    Q_OBJECT
public:
    explicit DisplayLayout(QWidget *parent) : QWidget(parent)
    {
        setMinimumSize(240, 120);
        setObjectName(QStringLiteral("displaysLayout"));
    }

    void setConfigurations(const QList<settings::ScreenConfiguration> &configurations, int selected)
    {
        m_configurations = configurations;
        m_selected = selected;
        update();
    }

Q_SIGNALS:
    void selected(int index);

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        look::paintBevel(&painter, rect(), look::panelBright(), true);
        const auto rects = screenRects();
        for (qsizetype index = 0; index < rects.size(); ++index) {
            if (rects[index].isEmpty())
                continue;
            const auto &configuration = m_configurations[index];
            const QRect screen = rects[index].toAlignedRect();
            // A monitor: bezel, then the desktop. The selected one is ringed
            // in the active tab's yellow.
            painter.fillRect(screen, index == m_selected ? look::activeTab() : look::frameEdge());
            const QRect desktop = screen.adjusted(3, 3, -3, -3);
            painter.fillRect(desktop, look::desktop());
            // The primary display is the one with the Deskbar.
            if (configuration.primary) {
                const QSize deskbar(qMax(6, desktop.width() / 7), qMax(3, desktop.height() / 9));
                const QRect bar(desktop.topRight() - QPoint(deskbar.width() - 1, 0), deskbar);
                painter.fillRect(bar, look::panel());
                painter.fillRect(bar.adjusted(0, 0, 0, -bar.height() / 2), look::deskbarHeaderTop());
            }
            painter.setPen(Qt::white);
            painter.drawText(desktop, Qt::AlignCenter, QString::number(index + 1));
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        const auto rects = screenRects();
        for (qsizetype index = 0; index < rects.size(); ++index) {
            if (rects[index].contains(event->position())) {
                emit selected(int(index));
                return;
            }
        }
    }

private:
    QList<QRectF> screenRects() const
    {
        QList<QRectF> result(m_configurations.size());
        QRect bounds;
        for (const auto &configuration : m_configurations) {
            if (configuration.enabled)
                bounds |= configuration.geometry();
        }
        if (bounds.isEmpty())
            return result;
        const qreal scale = qMin((width() - 24.0) / bounds.width(), (height() - 24.0) / bounds.height());
        const QPointF origin((width() - bounds.width() * scale) / 2, (height() - bounds.height() * scale) / 2);
        for (qsizetype index = 0; index < m_configurations.size(); ++index) {
            const auto &configuration = m_configurations[index];
            if (configuration.enabled)
                result[index] = QRectF(origin + QPointF(configuration.position - bounds.topLeft()) * scale,
                                       QSizeF(configuration.geometry().size()) * scale)
                                        .adjusted(1, 1, -1, -1);
        }
        return result;
    }

    QList<settings::ScreenConfiguration> m_configurations;
    int m_selected = -1;
};

DisplaysWindow::DisplaysWindow(DisplaysBackend *backend, QWidget *parent) : QWidget(parent), m_backend(backend)
{
    setWindowTitle(tr("Displays"));
    setWindowIcon(shell::themedIcon({QStringLiteral("preferences-desktop-display")}));
    auto *root = new QVBoxLayout(this);
    m_editor = new QWidget(this);
    auto *editor = new QHBoxLayout(m_editor);
    editor->setContentsMargins(0, 0, 0, 0);

    auto *displayBox = new QGroupBox(tr("Display info"), m_editor);
    auto *displayLayout = new QVBoxLayout(displayBox);
    m_layout = new DisplayLayout(displayBox);
    displayLayout->addWidget(m_layout, 1);
    m_displays = new QComboBox(displayBox);
    m_displays->setObjectName(QStringLiteral("displaysDisplay"));
    m_displays->setAccessibleName(tr("Display to edit"));
    displayLayout->addWidget(m_displays);
    m_information = new QLabel(displayBox);
    m_information->setWordWrap(true);
    displayLayout->addWidget(m_information);
    editor->addWidget(displayBox, 1);

    auto *options = new QGroupBox(m_editor);
    auto *form = new QFormLayout(options);
    auto *checks = new QHBoxLayout;
    m_enabled = new QCheckBox(tr("&Enabled"), options);
    m_enabled->setObjectName(QStringLiteral("displaysEnabled"));
    m_primary = new QCheckBox(tr("&Primary"), options);
    m_primary->setObjectName(QStringLiteral("displaysPrimary"));
    m_primary->setToolTip(tr("The primary display holds the Deskbar and the desktop icons."));
    checks->addWidget(m_enabled);
    checks->addWidget(m_primary);
    form->addRow(checks);
    m_resolutions = new QComboBox(options);
    m_resolutions->setObjectName(QStringLiteral("displaysResolution"));
    form->addRow(tr("&Resolution:"), m_resolutions);
    m_rates = new QComboBox(options);
    m_rates->setObjectName(QStringLiteral("displaysRefresh"));
    form->addRow(tr("Re&fresh rate:"), m_rates);
    m_dpi = new QSpinBox(options);
    m_dpi->setObjectName(QStringLiteral("displaysDpi"));
    m_dpi->setRange(96, 384);
    m_dpi->setSingleStep(24);
    m_dpi->setSuffix(tr(" DPI"));
    m_dpi->setToolTip(tr("96 DPI is 100% UI scale; 144 DPI is 150%; 192 DPI is 200%."));
    form->addRow(tr("&UI scale:"), m_dpi);
    auto *position = new QHBoxLayout;
    m_x = new QSpinBox(options);
    m_y = new QSpinBox(options);
    m_x->setObjectName(QStringLiteral("displaysX"));
    m_y->setObjectName(QStringLiteral("displaysY"));
    for (QSpinBox *spin : {m_x, m_y})
        spin->setRange(-32768, 32768);
    m_x->setPrefix(tr("X: "));
    m_y->setPrefix(tr("Y: "));
    position->addWidget(m_x);
    position->addWidget(m_y);
    form->addRow(tr("Position:"), position);
    auto *arrange = new QPushButton(tr("Arrange &left to right"), options);
    arrange->setObjectName(QStringLiteral("displaysArrange"));
    form->addRow(arrange);
    editor->addWidget(options, 1);
    root->addWidget(m_editor, 1);

    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("displaysStatus"));
    m_status->setWordWrap(true);
    root->addWidget(m_status);
    auto *buttons = new QHBoxLayout;
    m_revert = new QPushButton(tr("&Revert"), this);
    m_revert->setObjectName(QStringLiteral("displaysRevert"));
    m_keep = new QPushButton(tr("&Keep"), this);
    m_keep->setObjectName(QStringLiteral("displaysKeep"));
    m_apply = new QPushButton(tr("&Apply"), this);
    m_apply->setObjectName(QStringLiteral("displaysApply"));
    m_apply->setDefault(true);
    buttons->addWidget(m_revert);
    buttons->addStretch(1);
    buttons->addWidget(m_keep);
    buttons->addWidget(m_apply);
    root->addLayout(buttons);

    connect(m_layout, &DisplayLayout::selected, m_displays, &QComboBox::setCurrentIndex);
    connect(m_displays, &QComboBox::currentIndexChanged, this, &DisplaysWindow::selectDisplay);
    connect(m_resolutions, &QComboBox::currentIndexChanged, this, [this] {
        populateRates();
        store();
    });
    connect(m_rates, &QComboBox::currentIndexChanged, this, &DisplaysWindow::store);
    for (QSpinBox *spin : {m_dpi, m_x, m_y})
        connect(spin, &QSpinBox::valueChanged, this, &DisplaysWindow::store);
    connect(m_enabled, &QCheckBox::toggled, this, &DisplaysWindow::store);
    connect(m_primary, &QCheckBox::toggled, this, &DisplaysWindow::store);
    connect(arrange, &QPushButton::clicked, this, [this] {
        int x = 0;
        for (auto &configuration : m_draft) {
            if (configuration.enabled) {
                configuration.position = {x, 0};
                x += configuration.geometry().width();
            }
        }
        selectDisplay();
    });
    connect(m_apply, &QPushButton::clicked, this, [this] {
        m_status->setText(m_backend->preview(m_draft));
        updatePreviewState();
    });
    connect(m_keep, &QPushButton::clicked, this, [this] {
        m_status->setText(m_backend->confirm());
        updatePreviewState();
    });
    connect(m_revert, &QPushButton::clicked, this, [this] {
        if (m_backend->previewPending()) {
            m_status->setText(m_backend->revert());
        } else {
            // Nothing on screen to undo: throw the edits away.
            refresh();
        }
        updatePreviewState();
    });
    connect(m_backend, &DisplaysBackend::changed, this, [this] {
        if (!m_backend->previewPending())
            refresh();
    });
    connect(m_backend, &DisplaysBackend::previewChanged, this, &DisplaysWindow::updatePreviewState);
    connect(m_backend, &DisplaysBackend::recoveryFailed, m_status, &QLabel::setText);
    m_countdown = new QTimer(this);
    m_countdown->setInterval(500);
    connect(m_countdown, &QTimer::timeout, this, &DisplaysWindow::updatePreviewState);

    refresh();
    updatePreviewState();
    if (!m_backend->isConnected())
        m_status->setText(tr("B.QS is not running, so there are no displays to configure."));
}

void DisplaysWindow::closeEvent(QCloseEvent *event)
{
    // Closing the window must not keep a configuration nobody confirmed.
    if (m_backend->previewPending())
        m_backend->revert();
    QWidget::closeEvent(event);
}

void DisplaysWindow::refresh()
{
    m_updating = true;
    const int selected = qMax(0, m_displays->currentIndex());
    m_screens = m_backend->screens();
    m_draft.clear();
    m_displays->clear();
    for (const settings::Screen &screen : std::as_const(m_screens)) {
        m_draft.append(screen.configuration);
        m_displays->addItem(tr("%1. %2").arg(m_displays->count() + 1).arg(screen.configuration.id));
        m_displays->setItemData(m_displays->count() - 1, screen.description, Qt::ToolTipRole);
    }
    m_displays->setVisible(m_screens.size() > 1);
    m_displays->setCurrentIndex(qMin(selected, int(m_displays->count()) - 1));
    m_updating = false;
    m_editor->setEnabled(!m_screens.isEmpty());
    selectDisplay();
}

void DisplaysWindow::selectDisplay()
{
    const int index = m_displays->currentIndex();
    if (m_updating || index < 0 || index >= m_draft.size())
        return;
    m_updating = true;
    const settings::ScreenConfiguration &configuration = m_draft[index];
    const settings::Screen &screen = m_screens[index];
    if (screen.resizable) {
        m_information->setText(tr("%1\nNested: the resolution resizes its window.").arg(screen.description));
    } else if (screen.physicalSize.width() > 0 && screen.physicalSize.height() > 0) {
        m_information->setText(tr("%1\nPhysical DPI: %2 × %3")
                                       .arg(screen.description)
                                       .arg(configuration.mode.size.width() * 25.4 / screen.physicalSize.width(), 0, 'f', 0)
                                       .arg(configuration.mode.size.height() * 25.4 / screen.physicalSize.height(), 0, 'f', 0));
    } else {
        m_information->setText(screen.description);
    }
    m_enabled->setChecked(configuration.enabled);
    m_primary->setChecked(configuration.primary);
    m_dpi->setValue(configuration.dpi);
    m_x->setValue(configuration.position.x());
    m_y->setValue(configuration.position.y());
    m_resolutions->clear();
    QList<QSize> sizes;
    for (const settings::ScreenMode &mode : screen.modes) {
        if (!sizes.contains(mode.size))
            sizes.append(mode.size);
    }
    std::sort(sizes.begin(), sizes.end(), [](const QSize &a, const QSize &b) {
        return qint64(a.width()) * a.height() > qint64(b.width()) * b.height();
    });
    for (const QSize &size : std::as_const(sizes))
        m_resolutions->addItem(tr("%1 × %2").arg(size.width()).arg(size.height()), size);
    m_resolutions->setCurrentIndex(int(sizes.indexOf(configuration.mode.size)));
    m_updating = false;
    populateRates();
    m_layout->setConfigurations(m_draft, index);
}

void DisplaysWindow::populateRates()
{
    const int index = m_displays->currentIndex();
    if (m_updating || index < 0 || index >= m_draft.size() || m_resolutions->currentIndex() < 0)
        return;
    m_updating = true;
    const QSize size = m_resolutions->currentData().toSize();
    m_rates->clear();
    for (const settings::ScreenMode &mode : m_screens[index].modes) {
        if (mode.size != size)
            continue;
        m_rates->addItem(tr("%1 Hz").arg(mode.refreshRate / 1000.0, 0, 'f', 2), mode.refreshRate);
        if (mode == m_draft[index].mode)
            m_rates->setCurrentIndex(m_rates->count() - 1);
    }
    if (m_rates->currentIndex() < 0 && m_rates->count() > 0)
        m_rates->setCurrentIndex(0);
    m_updating = false;
}

void DisplaysWindow::store()
{
    const int index = m_displays->currentIndex();
    if (m_updating || index < 0 || index >= m_draft.size() || m_resolutions->currentIndex() < 0
        || m_rates->currentIndex() < 0)
        return;
    settings::ScreenConfiguration &configuration = m_draft[index];
    configuration.mode = {m_resolutions->currentData().toSize(), m_rates->currentData().toInt()};
    configuration.position = {m_x->value(), m_y->value()};
    configuration.dpi = m_dpi->value();
    configuration.enabled = m_enabled->isChecked();
    configuration.primary = m_primary->isChecked() && configuration.enabled;
    if (configuration.primary) {
        for (int other = 0; other < m_draft.size(); ++other) {
            if (other != index)
                m_draft[other].primary = false;
        }
    }
    // Exactly one enabled display is primary.
    if (std::none_of(m_draft.cbegin(), m_draft.cend(), [](const auto &c) { return c.primary; })) {
        for (auto &candidate : m_draft) {
            if (candidate.enabled) {
                candidate.primary = true;
                break;
            }
        }
    }
    m_updating = true;
    m_primary->setChecked(configuration.primary);
    m_updating = false;
    m_layout->setConfigurations(m_draft, index);
    updatePreviewState();
}

void DisplaysWindow::updatePreviewState()
{
    const bool pending = m_backend->previewPending();
    m_editor->setEnabled(!pending && !m_screens.isEmpty());
    m_keep->setVisible(pending);
    m_apply->setVisible(!pending);
    QList<settings::ScreenConfiguration> current;
    for (const settings::Screen &screen : std::as_const(m_screens))
        current.append(screen.configuration);
    m_apply->setEnabled(m_draft != current);
    m_revert->setEnabled(pending || m_draft != current);
    if (pending) {
        if (!m_countdown->isActive()) {
            m_countdown->start();
            m_keep->setFocus(Qt::OtherFocusReason);
        }
        m_status->setText(tr("Keep these display settings? Reverting in %1 seconds.")
                                  .arg(m_backend->secondsRemaining()));
    } else if (m_countdown->isActive()) {
        m_countdown->stop();
        refresh();
    }
}

} // namespace bqs::preferences

#include "DisplaysWindow.moc"
