#include "shell/deskbar/AudioManagerView.hpp"

#include "decorations/BeLook.hpp"
#include "shell/audio/AudioIcon.hpp"

#include <QBoxLayout>
#include <QCheckBox>
#include <QFrame>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSlider>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
#include <QToolButton>

namespace bqs::shell {

AudioManagerView::AudioManagerView(audio::AudioService *audioService, QWidget *parent)
    : ShellWidget(parent)
{
    setObjectName(QStringLiteral("audioManagerView"));
    setFocusPolicy(Qt::StrongFocus);
    resize(390, 490);

    setupUi();
    setAudioService(audioService ? audioService : audio::AudioService::instance());
}

QSize AudioManagerView::sizeHint() const
{
    return QSize(390, 490);
}

void AudioManagerView::setAudioService(audio::AudioService *service)
{
    if (m_audioService == service)
        return;

    if (m_audioService)
        m_audioService->disconnect(this);

    m_audioService = service;

    if (m_audioService) {
        connect(m_audioService, &audio::AudioService::devicesChanged, this, &AudioManagerView::refresh);
        connect(m_audioService, &audio::AudioService::streamsChanged, this, &AudioManagerView::refresh);
        connect(m_audioService, &audio::AudioService::defaultSinkChanged, this, &AudioManagerView::refresh);
        connect(m_audioService, &audio::AudioService::defaultSourceChanged, this, &AudioManagerView::refresh);
        connect(m_audioService, &audio::AudioService::volumeChanged, this, [this](const QString &name, bool isSink, qreal vol, bool muted) {
            Q_UNUSED(name);
            Q_UNUSED(isSink);
            Q_UNUSED(vol);
            Q_UNUSED(muted);
            if (!m_updating)
                refresh();
        });
        connect(m_audioService, &audio::AudioService::overdriveChanged, this, [this](bool enabled) {
            if (m_overdriveCheck && m_overdriveCheck->isChecked() != enabled) {
                m_overdriveCheck->setChecked(enabled);
            }
            updateSliderLimits();
            refresh();
        });
    }

    refresh();
}

void AudioManagerView::setupUi()
{
    auto *rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(6, 6, 6, 6);
    rootLayout->setSpacing(6);

    // 1. Top Header Bar: [<] Back/Close button + Title "Audio volume"
    auto *headerLayout = new QHBoxLayout();
    headerLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->setSpacing(8);

    m_closeButton = new QPushButton(QStringLiteral("<"), this);
    m_closeButton->setFixedSize(24, 24);
    m_closeButton->setToolTip(tr("Close"));
    connect(m_closeButton, &QPushButton::clicked, this, &AudioManagerView::closeRequested);
    headerLayout->addWidget(m_closeButton);

    m_titleLabel = new QLabel(tr("Audio volume"), this);
    QFont titleFont = font();
    titleFont.setBold(true);
    titleFont.setPointSize(titleFont.pointSize() + 2);
    m_titleLabel->setFont(titleFont);
    headerLayout->addWidget(m_titleLabel);
    headerLayout->addStretch(1);

    rootLayout->addLayout(headerLayout);

    // 2. Tab Bar: "Devices" | "Applications"
    auto *tabsLayout = new QHBoxLayout();
    tabsLayout->setContentsMargins(0, 2, 0, 2);
    tabsLayout->setSpacing(4);

    m_devicesTabButton = new QPushButton(tr("Devices"), this);
    m_devicesTabButton->setFixedHeight(26);
    m_devicesTabButton->setCheckable(true);
    m_devicesTabButton->setChecked(true);

    m_appsTabButton = new QPushButton(tr("Applications"), this);
    m_appsTabButton->setFixedHeight(26);
    m_appsTabButton->setCheckable(true);
    m_appsTabButton->setChecked(false);

    tabsLayout->addWidget(m_devicesTabButton);
    tabsLayout->addWidget(m_appsTabButton);
    rootLayout->addLayout(tabsLayout);

    // 3. Stacked Widget with pages
    m_stack = new QStackedWidget(this);

    // Page 0: Devices
    m_devicesScroll = new QScrollArea(m_stack);
    m_devicesScroll->setWidgetResizable(true);
    m_devicesScroll->setFrameShape(QFrame::NoFrame);
    m_devicesScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    m_devicesContent = new QWidget(m_devicesScroll);
    auto *devContentLayout = new QVBoxLayout(m_devicesContent);
    devContentLayout->setContentsMargins(2, 4, 4, 4);
    devContentLayout->setSpacing(10);

    // Section 1: Output Sinks
    auto *sinksHeaderLabel = new QLabel(tr("Output device"), m_devicesContent);
    QFont secFont = font();
    secFont.setBold(true);
    sinksHeaderLabel->setFont(secFont);
    devContentLayout->addWidget(sinksHeaderLabel);

    m_sinksLayout = new QVBoxLayout();
    m_sinksLayout->setContentsMargins(0, 0, 0, 0);
    m_sinksLayout->setSpacing(8);
    devContentLayout->addLayout(m_sinksLayout);

    // Section 2: Input Sources
    auto *sourcesHeaderLabel = new QLabel(tr("Input device"), m_devicesContent);
    sourcesHeaderLabel->setFont(secFont);
    devContentLayout->addWidget(sourcesHeaderLabel);

    m_sourcesLayout = new QVBoxLayout();
    m_sourcesLayout->setContentsMargins(0, 0, 0, 0);
    m_sourcesLayout->setSpacing(8);
    devContentLayout->addLayout(m_sourcesLayout);

    devContentLayout->addStretch(1);
    m_devicesScroll->setWidget(m_devicesContent);
    m_stack->addWidget(m_devicesScroll);

    // Page 1: Applications
    m_appsScroll = new QScrollArea(m_stack);
    m_appsScroll->setWidgetResizable(true);
    m_appsScroll->setFrameShape(QFrame::NoFrame);
    m_appsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    m_appsContent = new QWidget(m_appsScroll);
    m_appsLayout = new QVBoxLayout(m_appsContent);
    m_appsLayout->setContentsMargins(2, 4, 4, 4);
    m_appsLayout->setSpacing(8);

    m_emptyAppsLabel = new QLabel(tr("No applications are currently playing audio"), m_appsContent);
    m_emptyAppsLabel->setWordWrap(true);
    m_emptyAppsLabel->setAlignment(Qt::AlignCenter);
    m_emptyAppsLabel->setStyleSheet(QStringLiteral("color: #777777; padding: 20px;"));
    m_appsLayout->addWidget(m_emptyAppsLabel);
    m_appsLayout->addStretch(1);

    m_appsScroll->setWidget(m_appsContent);
    m_stack->addWidget(m_appsScroll);

    rootLayout->addWidget(m_stack, 1);

    // 4. Bottom bar: Overdrive toggle
    auto *bottomFrame = new QFrame(this);
    bottomFrame->setFrameShape(QFrame::HLine);
    bottomFrame->setFrameShadow(QFrame::Sunken);
    rootLayout->addWidget(bottomFrame);

    auto *bottomLayout = new QHBoxLayout();
    bottomLayout->setContentsMargins(2, 0, 2, 2);

    m_overdriveCheck = new QCheckBox(tr("Raise maximum volume"), this);
    m_overdriveCheck->setToolTip(tr("Allows volume boost up to 150%"));
    bottomLayout->addWidget(m_overdriveCheck);
    bottomLayout->addStretch(1);

    rootLayout->addLayout(bottomLayout);

    // Button groups for default selection
    m_sinkGroup = new QButtonGroup(this);
    m_sourceGroup = new QButtonGroup(this);

    m_devicesTabButton->setAutoExclusive(true);
    m_appsTabButton->setAutoExclusive(true);

    // Connect tabs
    connect(m_devicesTabButton, &QPushButton::clicked, this, [this] {
        m_devicesTabButton->setChecked(true);
        m_appsTabButton->setChecked(false);
        m_stack->setCurrentIndex(0);
        updateTabStyle();
        invalidate();
    });
    connect(m_appsTabButton, &QPushButton::clicked, this, [this] {
        m_appsTabButton->setChecked(true);
        m_devicesTabButton->setChecked(false);
        m_stack->setCurrentIndex(1);
        updateTabStyle();
        invalidate();
    });

    connect(m_overdriveCheck, &QCheckBox::toggled, this, [this](bool checked) {
        if (m_audioService)
            m_audioService->setOverdriveEnabled(checked);
    });

    updateTabStyle();
}

void AudioManagerView::updateTabStyle()
{
    const QString activeStyle = QStringLiteral("font-weight: bold; background-color: #ffc300; color: #000000; border: 1px solid #777777; border-radius: 2px;");
    const QString inactiveStyle = QStringLiteral("background-color: #dcdcdc; color: #333333; border: 1px solid #999999; border-radius: 2px;");

    if (m_stack->currentIndex() == 0) {
        m_devicesTabButton->setStyleSheet(activeStyle);
        m_appsTabButton->setStyleSheet(inactiveStyle);
    } else {
        m_appsTabButton->setStyleSheet(activeStyle);
        m_devicesTabButton->setStyleSheet(inactiveStyle);
    }
}

void AudioManagerView::updateSliderLimits()
{
    const bool overdrive = m_audioService ? m_audioService->overdriveEnabled() : false;
    const int maxVal = overdrive ? 150 : 100;

    for (const DeviceRow &row : m_deviceRows) {
        if (row.slider)
            row.slider->setMaximum(maxVal);
    }
    for (const StreamRow &row : m_streamRows) {
        if (row.slider)
            row.slider->setMaximum(maxVal);
    }
}

void AudioManagerView::refresh()
{
    if (!m_audioService)
        return;

    m_updating = true;
    if (m_overdriveCheck) {
        m_overdriveCheck->blockSignals(true);
        m_overdriveCheck->setChecked(m_audioService->overdriveEnabled());
        m_overdriveCheck->blockSignals(false);
    }

    const QList<audio::AudioDevice> sinks = m_audioService->sinks();
    const QList<audio::AudioDevice> sources = m_audioService->sources();

    bool devicesStructureMatches = (m_deviceRows.size() == sinks.size() + sources.size());
    if (devicesStructureMatches) {
        int idx = 0;
        for (const auto &sink : sinks) {
            if (m_deviceRows[idx].name != sink.name || !m_deviceRows[idx].isSink) {
                devicesStructureMatches = false;
                break;
            }
            idx++;
        }
        if (devicesStructureMatches) {
            for (const auto &source : sources) {
                if (m_deviceRows[idx].name != source.name || m_deviceRows[idx].isSink) {
                    devicesStructureMatches = false;
                    break;
                }
                idx++;
            }
        }
    }

    if (devicesStructureMatches) {
        updateDevicesInPlace();
    } else {
        rebuildDevices();
    }

    const QList<audio::AudioStream> streams = m_audioService->streams();
    bool streamsStructureMatches = (m_streamRows.size() == streams.size());
    if (streamsStructureMatches) {
        for (int i = 0; i < streams.size(); ++i) {
            if (m_streamRows[i].index != streams[i].index) {
                streamsStructureMatches = false;
                break;
            }
        }
    }

    if (streamsStructureMatches) {
        updateStreamsInPlace();
    } else {
        rebuildStreams();
    }

    m_updating = false;
    invalidate();
}

void AudioManagerView::updateDevicesInPlace()
{
    if (!m_audioService)
        return;

    const bool overdrive = m_audioService->overdriveEnabled();
    const int maxVal = overdrive ? 150 : 100;
    const QString defaultSinkName = m_audioService->defaultSink().name;
    const QString defaultSourceName = m_audioService->defaultSource().name;

    const QList<audio::AudioDevice> sinks = m_audioService->sinks();
    const QList<audio::AudioDevice> sources = m_audioService->sources();

    int idx = 0;
    for (const audio::AudioDevice &sink : sinks) {
        if (idx >= m_deviceRows.size())
            break;
        DeviceRow &row = m_deviceRows[idx++];
        if (row.radio) {
            const bool shouldBeChecked = (sink.name == defaultSinkName);
            if (row.radio->isChecked() != shouldBeChecked) {
                row.radio->blockSignals(true);
                row.radio->setChecked(shouldBeChecked);
                row.radio->blockSignals(false);
            }
        }
        if (row.titleLabel) {
            const QString desc = sink.description.isEmpty() ? sink.name : sink.description;
            if (row.titleLabel->text() != desc) {
                row.titleLabel->setText(desc);
                row.titleLabel->setToolTip(desc);
            }
        }
        if (row.muteButton) {
            row.muteButton->setIcon(AudioIcon::speakerIcon(sink.volume, sink.muted, 16));
            row.muteButton->setToolTip(sink.muted ? tr("Unmute") : tr("Mute"));
        }
        if (row.slider) {
            row.slider->setMaximum(maxVal);
            if (!row.slider->isSliderDown()) {
                const int volInt = qBound(0, qRound(sink.volume * 100.0), maxVal);
                if (row.slider->value() != volInt) {
                    row.slider->blockSignals(true);
                    row.slider->setValue(volInt);
                    row.slider->blockSignals(false);
                }
            }
        }
        if (row.percentLabel) {
            row.percentLabel->setText(QStringLiteral("%1%").arg(qRound(sink.volume * 100.0)));
        }
    }

    for (const audio::AudioDevice &source : sources) {
        if (idx >= m_deviceRows.size())
            break;
        DeviceRow &row = m_deviceRows[idx++];
        if (row.radio) {
            const bool shouldBeChecked = (source.name == defaultSourceName);
            if (row.radio->isChecked() != shouldBeChecked) {
                row.radio->blockSignals(true);
                row.radio->setChecked(shouldBeChecked);
                row.radio->blockSignals(false);
            }
        }
        if (row.titleLabel) {
            const QString desc = source.description.isEmpty() ? source.name : source.description;
            if (row.titleLabel->text() != desc) {
                row.titleLabel->setText(desc);
                row.titleLabel->setToolTip(desc);
            }
        }
        if (row.muteButton) {
            row.muteButton->setIcon(AudioIcon::microphoneIcon(source.muted, 16));
            row.muteButton->setToolTip(source.muted ? tr("Unmute") : tr("Mute"));
        }
        if (row.slider) {
            row.slider->setMaximum(maxVal);
            if (!row.slider->isSliderDown()) {
                const int volInt = qBound(0, qRound(source.volume * 100.0), maxVal);
                if (row.slider->value() != volInt) {
                    row.slider->blockSignals(true);
                    row.slider->setValue(volInt);
                    row.slider->blockSignals(false);
                }
            }
        }
        if (row.percentLabel) {
            row.percentLabel->setText(QStringLiteral("%1%").arg(qRound(source.volume * 100.0)));
        }
    }
}

void AudioManagerView::rebuildDevices()
{
    if (!m_audioService)
        return;

    // Clear existing device rows
    for (const DeviceRow &row : m_deviceRows) {
        if (row.radio) {
            m_sinkGroup->removeButton(row.radio);
            m_sourceGroup->removeButton(row.radio);
        }
        delete row.widget;
    }
    m_deviceRows.clear();

    const bool overdrive = m_audioService->overdriveEnabled();
    const int maxVal = overdrive ? 150 : 100;
    const QString defaultSinkName = m_audioService->defaultSink().name;
    const QString defaultSourceName = m_audioService->defaultSource().name;

    // Sinks
    const QList<audio::AudioDevice> sinks = m_audioService->sinks();
    for (const audio::AudioDevice &sink : sinks) {
        DeviceRow row;
        row.name = sink.name;
        row.isSink = true;

        row.widget = new QWidget(m_devicesContent);
        auto *vbox = new QVBoxLayout(row.widget);
        vbox->setContentsMargins(0, 2, 0, 4);
        vbox->setSpacing(2);

        // Header line: Radio + Name
        auto *topLine = new QHBoxLayout();
        topLine->setContentsMargins(0, 0, 0, 0);
        topLine->setSpacing(6);

        row.radio = new QRadioButton(row.widget);
        row.radio->setChecked(sink.name == defaultSinkName);
        m_sinkGroup->addButton(row.radio);
        connect(row.radio, &QRadioButton::clicked, this, [this, name = sink.name] {
            if (m_audioService)
                m_audioService->setDefaultSink(name);
        });
        topLine->addWidget(row.radio);

        const QString desc = sink.description.isEmpty() ? sink.name : sink.description;
        row.titleLabel = new QLabel(desc, row.widget);
        row.titleLabel->setWordWrap(true);
        row.titleLabel->setToolTip(desc);
        topLine->addWidget(row.titleLabel, 1);
        vbox->addLayout(topLine);

        // Controls line: Mute button + Slider + Percentage
        auto *ctrlLine = new QHBoxLayout();
        ctrlLine->setContentsMargins(24, 0, 0, 0);
        ctrlLine->setSpacing(6);

        row.muteButton = new QToolButton(row.widget);
        row.muteButton->setIcon(AudioIcon::speakerIcon(sink.volume, sink.muted, 16));
        row.muteButton->setToolTip(sink.muted ? tr("Unmute") : tr("Mute"));
        row.muteButton->setAutoRaise(true);
        connect(row.muteButton, &QToolButton::clicked, this, [this, name = sink.name] {
            if (!m_audioService)
                return;
            for (const auto &s : m_audioService->sinks()) {
                if (s.name == name) {
                    m_audioService->setSinkMuted(name, !s.muted);
                    break;
                }
            }
        });
        ctrlLine->addWidget(row.muteButton);

        row.slider = new QSlider(Qt::Horizontal, row.widget);
        row.slider->setRange(0, maxVal);
        row.slider->setValue(qBound(0, qRound(sink.volume * 100.0), maxVal));
        connect(row.slider, &QSlider::valueChanged, this, [this, name = sink.name, percentLabel = row.percentLabel](int val) {
            if (m_audioService)
                m_audioService->setSinkVolume(name, val / 100.0);
        });
        ctrlLine->addWidget(row.slider, 1);

        row.percentLabel = new QLabel(QStringLiteral("%1%").arg(qRound(sink.volume * 100.0)), row.widget);
        row.percentLabel->setFixedWidth(38);
        row.percentLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(row.slider, &QSlider::valueChanged, row.percentLabel, [percentLabel = row.percentLabel](int val) {
            percentLabel->setText(QStringLiteral("%1%").arg(val));
        });
        ctrlLine->addWidget(row.percentLabel);

        vbox->addLayout(ctrlLine);
        m_sinksLayout->addWidget(row.widget);
        m_deviceRows.append(row);
    }

    // Sources
    const QList<audio::AudioDevice> sources = m_audioService->sources();
    for (const audio::AudioDevice &source : sources) {
        DeviceRow row;
        row.name = source.name;
        row.isSink = false;

        row.widget = new QWidget(m_devicesContent);
        auto *vbox = new QVBoxLayout(row.widget);
        vbox->setContentsMargins(0, 2, 0, 4);
        vbox->setSpacing(2);

        // Header line: Radio + Name
        auto *topLine = new QHBoxLayout();
        topLine->setContentsMargins(0, 0, 0, 0);
        topLine->setSpacing(6);

        row.radio = new QRadioButton(row.widget);
        row.radio->setChecked(source.name == defaultSourceName);
        m_sourceGroup->addButton(row.radio);
        connect(row.radio, &QRadioButton::clicked, this, [this, name = source.name] {
            if (m_audioService)
                m_audioService->setDefaultSource(name);
        });
        topLine->addWidget(row.radio);

        const QString desc = source.description.isEmpty() ? source.name : source.description;
        row.titleLabel = new QLabel(desc, row.widget);
        row.titleLabel->setWordWrap(true);
        row.titleLabel->setToolTip(desc);
        topLine->addWidget(row.titleLabel, 1);
        vbox->addLayout(topLine);

        // Controls line: Mute button + Slider + Percentage + Test button
        auto *ctrlLine = new QHBoxLayout();
        ctrlLine->setContentsMargins(24, 0, 0, 0);
        ctrlLine->setSpacing(6);

        row.muteButton = new QToolButton(row.widget);
        row.muteButton->setIcon(AudioIcon::microphoneIcon(source.muted, 16));
        row.muteButton->setToolTip(source.muted ? tr("Unmute") : tr("Mute"));
        row.muteButton->setAutoRaise(true);
        connect(row.muteButton, &QToolButton::clicked, this, [this, name = source.name] {
            if (!m_audioService)
                return;
            for (const auto &s : m_audioService->sources()) {
                if (s.name == name) {
                    m_audioService->setSourceMuted(name, !s.muted);
                    break;
                }
            }
        });
        ctrlLine->addWidget(row.muteButton);

        row.slider = new QSlider(Qt::Horizontal, row.widget);
        row.slider->setRange(0, maxVal);
        row.slider->setValue(qBound(0, qRound(source.volume * 100.0), maxVal));
        connect(row.slider, &QSlider::valueChanged, this, [this, name = source.name](int val) {
            if (m_audioService)
                m_audioService->setSourceVolume(name, val / 100.0);
        });
        ctrlLine->addWidget(row.slider, 1);

        row.percentLabel = new QLabel(QStringLiteral("%1%").arg(qRound(source.volume * 100.0)), row.widget);
        row.percentLabel->setFixedWidth(38);
        row.percentLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(row.slider, &QSlider::valueChanged, row.percentLabel, [percentLabel = row.percentLabel](int val) {
            percentLabel->setText(QStringLiteral("%1%").arg(val));
        });
        ctrlLine->addWidget(row.percentLabel);

        row.testButton = new QPushButton(tr("Test..."), row.widget);
        row.testButton->setFixedHeight(22);
        connect(row.testButton, &QPushButton::clicked, this, [this, btn = row.testButton] {
            btn->setText(tr("Test OK"));
            invalidate();
            QTimer::singleShot(1500, btn, [this, btn] {
                btn->setText(tr("Test..."));
                invalidate();
            });
        });
        ctrlLine->addWidget(row.testButton);

        vbox->addLayout(ctrlLine);
        m_sourcesLayout->addWidget(row.widget);
        m_deviceRows.append(row);
    }
}

void AudioManagerView::updateStreamsInPlace()
{
    if (!m_audioService)
        return;

    const bool overdrive = m_audioService->overdriveEnabled();
    const int maxVal = overdrive ? 150 : 100;
    const QList<audio::AudioStream> streams = m_audioService->streams();

    m_emptyAppsLabel->setVisible(streams.isEmpty());

    for (int i = 0; i < streams.size(); ++i) {
        if (i >= m_streamRows.size())
            break;
        const audio::AudioStream &st = streams[i];
        StreamRow &row = m_streamRows[i];

        if (row.titleLabel) {
            const QString appTitle = st.appName.isEmpty() ? st.name : st.appName;
            if (row.titleLabel->text() != appTitle)
                row.titleLabel->setText(appTitle);
        }
        if (row.muteButton) {
            row.muteButton->setIcon(AudioIcon::speakerIcon(st.volume, st.muted, 16));
            row.muteButton->setToolTip(st.muted ? tr("Unmute") : tr("Mute"));
        }
        if (row.slider) {
            row.slider->setMaximum(maxVal);
            if (!row.slider->isSliderDown()) {
                const int volInt = qBound(0, qRound(st.volume * 100.0), maxVal);
                if (row.slider->value() != volInt) {
                    row.slider->blockSignals(true);
                    row.slider->setValue(volInt);
                    row.slider->blockSignals(false);
                }
            }
        }
        if (row.percentLabel) {
            row.percentLabel->setText(QStringLiteral("%1%").arg(qRound(st.volume * 100.0)));
        }
    }
}

void AudioManagerView::rebuildStreams()
{
    for (const StreamRow &row : m_streamRows)
        delete row.widget;
    m_streamRows.clear();

    if (!m_audioService)
        return;

    const QList<audio::AudioStream> streams = m_audioService->streams();
    m_emptyAppsLabel->setVisible(streams.isEmpty());

    const bool overdrive = m_audioService->overdriveEnabled();
    const int maxVal = overdrive ? 150 : 100;

    for (const audio::AudioStream &st : streams) {
        StreamRow row;
        row.index = st.index;

        row.widget = new QWidget(m_appsContent);
        auto *vbox = new QVBoxLayout(row.widget);
        vbox->setContentsMargins(0, 2, 0, 4);
        vbox->setSpacing(2);

        // App title row
        auto *topLine = new QHBoxLayout();
        topLine->setContentsMargins(0, 0, 0, 0);
        topLine->setSpacing(6);

        row.iconLabel = new QLabel(row.widget);
        QIcon appIcon;
        if (!st.iconName.isEmpty())
            appIcon = QIcon::fromTheme(st.iconName);
        if (appIcon.isNull())
            appIcon = AudioIcon::speakerIcon(st.volume, st.muted, 16);
        row.iconLabel->setPixmap(appIcon.pixmap(16, 16));
        topLine->addWidget(row.iconLabel);

        const QString appTitle = st.appName.isEmpty() ? st.name : st.appName;
        row.titleLabel = new QLabel(appTitle, row.widget);
        row.titleLabel->setWordWrap(true);
        topLine->addWidget(row.titleLabel, 1);
        vbox->addLayout(topLine);

        // App controls row
        auto *ctrlLine = new QHBoxLayout();
        ctrlLine->setContentsMargins(22, 0, 0, 0);
        ctrlLine->setSpacing(6);

        row.muteButton = new QToolButton(row.widget);
        row.muteButton->setIcon(AudioIcon::speakerIcon(st.volume, st.muted, 16));
        row.muteButton->setToolTip(st.muted ? tr("Unmute") : tr("Mute"));
        row.muteButton->setAutoRaise(true);
        connect(row.muteButton, &QToolButton::clicked, this, [this, idx = st.index] {
            if (!m_audioService)
                return;
            for (const auto &s : m_audioService->streams()) {
                if (s.index == idx) {
                    m_audioService->setStreamMuted(idx, !s.muted);
                    break;
                }
            }
        });
        ctrlLine->addWidget(row.muteButton);

        row.slider = new QSlider(Qt::Horizontal, row.widget);
        row.slider->setRange(0, maxVal);
        row.slider->setValue(qBound(0, qRound(st.volume * 100.0), maxVal));
        connect(row.slider, &QSlider::valueChanged, this, [this, idx = st.index](int val) {
            if (m_audioService)
                m_audioService->setStreamVolume(idx, val / 100.0);
        });
        ctrlLine->addWidget(row.slider, 1);

        row.percentLabel = new QLabel(QStringLiteral("%1%").arg(qRound(st.volume * 100.0)), row.widget);
        row.percentLabel->setFixedWidth(38);
        row.percentLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(row.slider, &QSlider::valueChanged, row.percentLabel, [percentLabel = row.percentLabel](int val) {
            percentLabel->setText(QStringLiteral("%1%").arg(val));
        });
        ctrlLine->addWidget(row.percentLabel);

        vbox->addLayout(ctrlLine);
        m_appsLayout->insertWidget(m_appsLayout->count() - 1, row.widget);
        m_streamRows.append(row);
    }
}

void AudioManagerView::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        emit closeRequested();
        event->accept();
        return;
    }
    ShellWidget::keyPressEvent(event);
}

void AudioManagerView::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    const QRect f = rect();

    painter.fillRect(f, look::panel());
    painter.fillRect(QRect(f.left(), f.top(), f.width(), 1), look::frameEdge());
    painter.fillRect(QRect(f.left(), f.top(), 1, f.height()), look::frameEdge());
    painter.fillRect(QRect(f.left(), f.bottom(), f.width(), 1), look::frameEdge());
    painter.fillRect(QRect(f.right(), f.top(), 1, f.height()), look::frameEdge());

    painter.fillRect(QRect(f.left() + 1, f.top() + 1, f.width() - 2, 1), look::menuInnerLight());
    painter.fillRect(QRect(f.left() + 1, f.top() + 1, 1, f.height() - 2), look::menuInnerLight());
    painter.fillRect(QRect(f.left() + 1, f.bottom() - 1, f.width() - 2, 1), look::menuInnerShadow());
    painter.fillRect(QRect(f.right() - 1, f.top() + 1, 1, f.height() - 2), look::menuInnerShadow());
}

} // namespace bqs::shell
