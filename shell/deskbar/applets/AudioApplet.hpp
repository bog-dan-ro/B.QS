#pragma once

#include "shell/deskbar/applets/DeskbarApplet.hpp"
#include "shell/audio/AudioService.hpp"
#include "shell/MenuView.hpp"

#include <functional>
#include <QPointer>

namespace bqs::shell {

class AudioApplet final : public DeskbarApplet
{
    Q_OBJECT

public:
    enum MenuActionId {
        ActionToggleMute = 1,
        ActionOpenManager = 2,
        ActionToggleOverdrive = 3,
        ActionVolume25 = 25,
        ActionVolume50 = 50,
        ActionVolume75 = 75,
        ActionVolume100 = 100,
        ActionVolume150 = 150,
    };

    explicit AudioApplet(audio::AudioService *audioService = nullptr, QWidget *parent = nullptr);
    ~AudioApplet() override = default;

    QSize sizeHint() const override;

    audio::AudioService *audioService() const { return m_audioService; }
    void setAudioService(audio::AudioService *service);

    QString toolTipTitle() const;
    QString toolTipDetailedText() const;
    QIcon toolTipIcon() const;

    QList<MenuItem> buildMenuItems() const;
    void handleMenuItemTriggered(int id);

Q_SIGNALS:
    void audioManagerRequested(const QPoint &anchor);
    void toolTipRequested(const QIcon &icon, const QString &title, const QString &text, const QPoint &anchor);
    void toolTipHidden();
    void customMenuRequested(const QList<bqs::shell::MenuItem> &items, const QPoint &anchor, std::function<void(int)> onTriggered);

protected:
    void paintEvent(QPaintEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void onPause() override;
    void onResume() override;

private:
    void updateToolTip();

    QPointer<audio::AudioService> m_audioService;
    QPoint m_lastGlobalPos;
    bool m_hovered = false;
    Qt::MouseButton m_pressedButton = Qt::NoButton;
};

} // namespace bqs::shell
