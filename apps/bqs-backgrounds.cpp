// Backgrounds: B.QS's desktop preferences. See backgrounds/BackgroundsWindow.hpp.
#include "apps/backgrounds/BackgroundsWindow.hpp"
#include "apps/backgrounds/DesktopBackend.hpp"
#include "apps/common/PreferencesApplication.hpp"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    if (!bqs::preferences::setUpPreferencesApplication(app, QStringLiteral("bqs-backgrounds"),
                                                       QStringLiteral("Backgrounds")))
        return 0;
    bqs::preferences::BusDesktopBackend backend;
    bqs::preferences::BackgroundsWindow window(&backend);
    window.show();
    return app.exec();
}
