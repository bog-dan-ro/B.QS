#pragma once

#include <QWidget>

namespace bqs::shell {

class DeskbarApplet : public QWidget
{
    Q_OBJECT

public:
    explicit DeskbarApplet(QWidget *parent = nullptr);
    ~DeskbarApplet() override = default;

    bool isPaused() const { return m_paused; }
    virtual void setPaused(bool paused);

Q_SIGNALS:
    void pausedChanged(bool paused);

protected:
    virtual void onPause() {}
    virtual void onResume() {}

private:
    bool m_paused = false;
};

} // namespace bqs::shell
