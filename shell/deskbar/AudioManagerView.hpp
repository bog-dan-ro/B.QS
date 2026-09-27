#pragma once

#include "shell/ShellWidget.hpp"
#include "shell/audio/AudioService.hpp"
#include "shell/audio/AudioTypes.hpp"

#include <QButtonGroup>
#include <QList>
#include <QPointer>

class QCheckBox;
class QLabel;
class QPushButton;
class QRadioButton;
class QScrollArea;
class QSlider;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;

namespace bqs::shell {

class AudioManagerView final : public ShellWidget
{
    Q_OBJECT

public:
    explicit AudioManagerView(audio::AudioService *audioService = nullptr, QWidget *parent = nullptr);
    ~AudioManagerView() override = default;

    QSize sizeHint() const override;
    audio::AudioService *audioService() const { return m_audioService; }
    void setAudioService(audio::AudioService *service);

    void refresh();

Q_SIGNALS:
    void closeRequested();

protected:
    void paintEvent(QPaintEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    struct DeviceRow
    {
        QString name;
        bool isSink = true;
        QWidget *widget = nullptr;
        QRadioButton *radio = nullptr;
        QLabel *titleLabel = nullptr;
        QToolButton *muteButton = nullptr;
        QSlider *slider = nullptr;
        QLabel *percentLabel = nullptr;
        QPushButton *testButton = nullptr;
    };

    struct StreamRow
    {
        uint32_t index = 0;
        QWidget *widget = nullptr;
        QLabel *iconLabel = nullptr;
        QLabel *titleLabel = nullptr;
        QToolButton *muteButton = nullptr;
        QSlider *slider = nullptr;
        QLabel *percentLabel = nullptr;
    };

    void setupUi();
    void setupConnections();
    void updateTabStyle();
    void rebuildDevices();
    void updateDevicesInPlace();
    void rebuildStreams();
    void updateStreamsInPlace();
    void updateSliderLimits();

    QPointer<audio::AudioService> m_audioService;

    // Header
    QPushButton *m_closeButton = nullptr;
    QLabel *m_titleLabel = nullptr;

    // Tabs
    QPushButton *m_devicesTabButton = nullptr;
    QPushButton *m_appsTabButton = nullptr;
    QStackedWidget *m_stack = nullptr;

    // Devices page
    QScrollArea *m_devicesScroll = nullptr;
    QWidget *m_devicesContent = nullptr;
    QVBoxLayout *m_sinksLayout = nullptr;
    QVBoxLayout *m_sourcesLayout = nullptr;
    QButtonGroup *m_sinkGroup = nullptr;
    QButtonGroup *m_sourceGroup = nullptr;
    QList<DeviceRow> m_deviceRows;

    // Applications page
    QScrollArea *m_appsScroll = nullptr;
    QWidget *m_appsContent = nullptr;
    QVBoxLayout *m_appsLayout = nullptr;
    QLabel *m_emptyAppsLabel = nullptr;
    QList<StreamRow> m_streamRows;

    // Bottom bar
    QCheckBox *m_overdriveCheck = nullptr;
    bool m_updating = false;
};

} // namespace bqs::shell
