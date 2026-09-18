#include <bqs/style/BQSStyle.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDebug>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenuBar>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollBar>
#include <QSlider>
#include <QSpinBox>
#include <QStyleFactory>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

namespace {

QWidget *makeControlsPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);

    auto *buttons = new QGroupBox(QStringLiteral("Buttons"));
    auto *buttonRow = new QHBoxLayout(buttons);
    auto *normal = new QPushButton(QStringLiteral("Normal"));
    auto *defaultButton = new QPushButton(QStringLiteral("Default"));
    defaultButton->setDefault(true);
    auto *disabled = new QPushButton(QStringLiteral("Disabled"));
    disabled->setEnabled(false);
    buttonRow->addWidget(normal);
    buttonRow->addWidget(defaultButton);
    buttonRow->addWidget(disabled);
    layout->addWidget(buttons);

    auto *choices = new QGroupBox(QStringLiteral("Choices"));
    auto *choiceRow = new QHBoxLayout(choices);
    auto *check = new QCheckBox(QStringLiteral("Checkbox"));
    check->setChecked(true);
    auto *radio1 = new QRadioButton(QStringLiteral("Radio A"));
    auto *radio2 = new QRadioButton(QStringLiteral("Radio B"));
    radio1->setChecked(true);
    choiceRow->addWidget(check);
    choiceRow->addWidget(radio1);
    choiceRow->addWidget(radio2);
    choiceRow->addStretch();
    layout->addWidget(choices);

    auto *fields = new QGroupBox(QStringLiteral("Fields"));
    auto *form = new QFormLayout(fields);
    form->addRow(QStringLiteral("Text:"), new QLineEdit(QStringLiteral("B.QS")));

    auto *combo = new QComboBox;
    combo->addItems({ QStringLiteral("BeOS"), QStringLiteral("Wayland"), QStringLiteral("SPARC64") });
    form->addRow(QStringLiteral("Combo:"), combo);

    auto *spin = new QSpinBox;
    spin->setRange(0, 100);
    spin->setValue(42);
    form->addRow(QStringLiteral("Spin:"), spin);
    layout->addWidget(fields);

    auto *progress = new QProgressBar;
    progress->setValue(68);
    layout->addWidget(progress);

    auto *slider = new QSlider(Qt::Horizontal);
    slider->setRange(0, 100);
    slider->setValue(35);
    layout->addWidget(slider);

    auto *scroll = new QScrollBar(Qt::Horizontal);
    scroll->setRange(0, 100);
    scroll->setPageStep(20);
    scroll->setValue(30);
    layout->addWidget(scroll);

    layout->addStretch();
    return page;
}

QWidget *makeListPage()
{
    auto *list = new QListWidget;
    list->addItems({ QStringLiteral("Tracker"), QStringLiteral("Terminal"), QStringLiteral("StyledEdit"),
                     QStringLiteral("Quake III Arena") });
    list->setCurrentRow(1);
    return list;
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("BQSStyle Gallery"));
    // --plugin is reserved by QGuiApplication for QPA plugins.
    const bool usePlugin = app.arguments().contains(QStringLiteral("--style-plugin"));
    QString screenshotPath;
    for (const QString &argument : app.arguments()) {
        if (argument.startsWith(QStringLiteral("--screenshot=")))
            screenshotPath = argument.sliced(QStringLiteral("--screenshot=").size());
    }
    if (usePlugin) {
        if (QStyle *style = QStyleFactory::create(QStringLiteral("BQS"))) {
            app.setStyle(style);
        } else {
            qCritical("BQS style plugin was not found. Set QT_PLUGIN_PATH or install the plugin first.");
            return 2;
        }
    } else {
        app.setStyle(new bqs::style::BQSStyle);
    }
    app.setPalette(app.style()->standardPalette());

    QMainWindow window;
    window.setWindowTitle(QStringLiteral("BQSStyle gallery"));
    window.resize(720, 500);

    auto *fileMenu = window.menuBar()->addMenu(QStringLiteral("File"));
    fileMenu->addAction(QStringLiteral("New"));
    fileMenu->addAction(QStringLiteral("Open…"));
    fileMenu->addSeparator();
    fileMenu->addAction(QStringLiteral("Quit"), &app, &QApplication::quit);

    auto *editMenu = window.menuBar()->addMenu(QStringLiteral("Edit"));
    auto *checkable = editMenu->addAction(QStringLiteral("Show grid"));
    checkable->setCheckable(true);
    checkable->setChecked(true);
    editMenu->addMenu(QStringLiteral("Submenu"))->addAction(QStringLiteral("Nested action"));

    auto *tabs = new QTabWidget;
    tabs->addTab(makeControlsPage(), QStringLiteral("Controls"));
    tabs->addTab(makeListPage(), QStringLiteral("Lists"));
    window.setCentralWidget(tabs);

    window.show();
    if (!screenshotPath.isEmpty()) {
        QTimer::singleShot(0, &window, [&app, &window, screenshotPath] {
            app.processEvents();
            app.exit(window.grab().save(screenshotPath) ? 0 : 3);
        });
    }
    return app.exec();
}
