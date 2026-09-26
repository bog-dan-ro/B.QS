#pragma once

#include "shell/deskbar/applets/DeskbarApplet.hpp"

class QLabel;
class QTimer;

namespace bqs::shell {

class ClockApplet final : public DeskbarApplet
{
    Q_OBJECT

public:
    explicit ClockApplet(QWidget *parent = nullptr);

    QSize sizeHint() const override;
    QString timeText() const;

protected:
    void onPause() override;
    void onResume() override;

private Q_SLOTS:
    void updateClock();

private:
    QLabel *m_label = nullptr;
    QTimer *m_timer = nullptr;
};

} // namespace bqs::shell
