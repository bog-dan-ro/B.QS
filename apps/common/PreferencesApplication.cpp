#include "apps/common/PreferencesApplication.hpp"

#include "settings/DesktopSettings.hpp"
#include "shell/applications/ApplicationIcon.hpp"

#include <QApplication>
#include <QDBusConnection>
#include <QDebug>
#include <QSpinBox>
#include <QStyleOptionSpinBox>

#ifdef BQS_HAVE_STYLE
#  include <bqs/style/BQSStyle.hpp>
#endif

namespace bqs::preferences {

bool setUpPreferencesApplication(QApplication &app, const QString &desktopId, const QString &name)
{
#ifdef BQS_HAVE_STYLE
    app.setStyle(new bqs::style::BQSStyle);
    app.setPalette(app.style()->standardPalette());
#endif
    QCoreApplication::setOrganizationName(QStringLiteral("BQS"));
    QCoreApplication::setApplicationName(name);
    QGuiApplication::setApplicationDisplayName(name);
    QGuiApplication::setDesktopFileName(desktopId);
    shell::configureApplicationIconTheme(settings::DesktopSettings::load().iconTheme);

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return true;
    // One window per preference application, like Haiku's.
    const QString unique = QStringLiteral("org.bqs.Preferences.") + name;
    if (!bus.registerService(unique)) {
        qInfo().noquote() << name << "is already running";
        return false;
    }
    return true;
}

void fitSpinBox(QSpinBox *spin)
{
    const QFontMetrics metrics = spin->fontMetrics();
    int text = 0;
    for (int value : {spin->minimum(), spin->maximum()})
        text = qMax(text, metrics.horizontalAdvance(spin->prefix() + spin->locale().toString(value) + spin->suffix()));
    QStyleOptionSpinBox option;
    option.initFrom(spin);
    // Measure at the style's own size: the widget is not laid out yet.
    option.rect = QRect(QPoint(), spin->sizeHint());
    option.buttonSymbols = spin->buttonSymbols();
    option.frame = spin->hasFrame();
    option.subControls = QStyle::SC_SpinBoxFrame | QStyle::SC_SpinBoxEditField | QStyle::SC_SpinBoxUp
                         | QStyle::SC_SpinBoxDown;
    const QRect field = spin->style()->subControlRect(QStyle::CC_SpinBox, &option, QStyle::SC_SpinBoxEditField, spin);
    // What the style keeps for buttons and frame, around the text field.
    const int chrome = qMax(0, spin->sizeHint().width() - field.width());
    spin->setMinimumWidth(text + chrome + metrics.horizontalAdvance(QLatin1Char('0')));
}

} // namespace bqs::preferences
