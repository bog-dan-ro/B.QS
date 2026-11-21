#pragma once

#include <QString>

class QApplication;
class QSpinBox;

namespace bqs::preferences {

/*!
 * Make \a app a B.QS preference application.
 *
 * It gets the B.QS style and palette when they are built, the icon theme the
 * desktop uses, and \a desktopId as its desktop file name - the xdg-shell
 * app_id, by which the Deskbar names its window and B.QS finds it to raise
 * it. Returns false when an instance is already running, and the caller
 * exits: B.QS raises the existing window instead.
 */
bool setUpPreferencesApplication(QApplication &app, const QString &desktopId, const QString &name);

//! Wide enough for the longest value with its prefix and suffix, buttons included.
void fitSpinBox(QSpinBox *spin);

} // namespace bqs::preferences
