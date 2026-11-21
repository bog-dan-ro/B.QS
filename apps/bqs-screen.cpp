// Screen: B.QS's display preferences. See screen/ScreenWindow.hpp.
#include "apps/common/PreferencesApplication.hpp"
#include "apps/screen/ScreenBackend.hpp"
#include "apps/screen/ScreenWindow.hpp"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    if (!bqs::preferences::setUpPreferencesApplication(app, QStringLiteral("bqs-screen"), QStringLiteral("Screen")))
        return 0;
    bqs::preferences::BusScreenBackend backend;
    bqs::preferences::ScreenWindow window(&backend);
    window.show();
    return app.exec();
}
