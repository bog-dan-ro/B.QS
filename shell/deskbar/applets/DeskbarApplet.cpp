#include "shell/deskbar/applets/DeskbarApplet.hpp"

namespace bqs::shell {

DeskbarApplet::DeskbarApplet(QWidget *parent) : QWidget(parent)
{
}

void DeskbarApplet::setPaused(bool paused)
{
    if (m_paused == paused)
        return;
    m_paused = paused;
    if (m_paused)
        onPause();
    else
        onResume();
    emit pausedChanged(m_paused);
}

} // namespace bqs::shell
