// Displays: B.QS's display preferences. See displays/DisplaysWindow.hpp.
#include "apps/common/PreferencesApplication.hpp"
#include "apps/displays/DisplaysBackend.hpp"
#include "apps/displays/DisplaysWindow.hpp"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    if (!bqs::preferences::setUpPreferencesApplication(app, QStringLiteral("bqs-display-settings"), QStringLiteral("Displays")))
        return 0;
    bqs::preferences::BusDisplaysBackend backend;
    bqs::preferences::DisplaysWindow window(&backend);
    window.show();
    return app.exec();
}
