
#include <QApplication>
#include <QImage>
#include <QDebug>
#include "shell/MenuView.hpp"
#include "shell/deskbar/applets/AudioApplet.hpp"
#include "shell/deskbar/applets/SystemMonitorApplet.hpp"
#include "shell/audio/MockAudioBackend.hpp"
#include "shell/audio/AudioService.hpp"

int main(int argc, char **argv) {
    qputenv("XDG_CURRENT_DESKTOP", "BQS");
    QApplication app(argc, argv);
    QFont f("Noto Sans", 11);
    app.setFont(f);

    bqs::shell::SystemMonitorApplet monitor;
    bqs::shell::MenuView sysMenu;
    sysMenu.setFont(f);
    sysMenu.setItems(monitor.buildMenuItems());
    QSize sysSize = sysMenu.preferredSize();
    sysMenu.resize(sysSize);
    QImage imgSys = sysMenu.backingImage(1.0);
    imgSys.save("/home/bogdan/.gemini/antigravity-cli/brain/843d1d9a-61b5-4a8b-be4b-f6f409f02c4b/menu_sys_11pt.png");

    auto *mock = new bqs::audio::MockAudioBackend;
    bqs::audio::AudioService service(mock);
    bqs::shell::AudioApplet audio(&service);
    bqs::shell::MenuView audioMenu;
    audioMenu.setFont(f);
    audioMenu.setItems(audio.buildMenuItems());
    QSize audioSize = audioMenu.preferredSize();
    audioMenu.resize(audioSize);
    QImage imgAudio = audioMenu.backingImage(1.0);
    imgAudio.save("/home/bogdan/.gemini/antigravity-cli/brain/843d1d9a-61b5-4a8b-be4b-f6f409f02c4b/menu_audio_11pt.png");

    qDebug() << "Sys size:" << sysSize << "Audio size:" << audioSize;
    return 0;
}
