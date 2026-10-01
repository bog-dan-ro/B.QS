#include <QApplication>
#include <QByteArray>
#include <QElapsedTimer>
#include <QPainter>
#include <QTimer>
#include <QWidget>

#include <cstdio>

class ResizeProbe final : public QWidget
{
protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(35, 65, 95));
        painter.setPen(Qt::white);
        painter.drawText(rect(), Qt::AlignCenter, QStringLiteral("Resize probe"));
    }
};

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const bool large = argc > 1 && QByteArray(argv[1]) == "--large";
    const int baseWidth = large ? 1600 : 640;
    const int baseHeight = large ? 750 : 420;
    ResizeProbe window;
    window.setWindowTitle(QStringLiteral("B.QS resize probe"));
    window.resize(baseWidth, baseHeight);
    window.show();

    QElapsedTimer elapsed;
    QTimer timer;
    int step = 0;
    QObject::connect(&timer, &QTimer::timeout, &app, [&] {
        if (step == 240) {
            std::printf("resizeprobe mode=%s steps=%d elapsed_ms=%lld\n",
                        large ? "large" : "small", step,
                        static_cast<long long>(elapsed.elapsed()));
            app.quit();
            return;
        }
        // Every size stays in one power-of-two allocation: 1024x1024 or
        // 2048x1024. The large mode approaches an 1800x800 window.
        window.resize(baseWidth + (step % 50) * 4,
                      baseHeight + ((step * 3) % 50) * 3);
        window.update();
        ++step;
    });
    QTimer::singleShot(500, &app, [&] {
        elapsed.start();
        timer.start(50);
    });
    return app.exec();
}
