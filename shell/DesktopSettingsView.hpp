#pragma once

#include "shell/ShellWidget.hpp"

class QCheckBox;
class QButtonGroup;
class QListWidget;
class QLabel;
class QLineEdit;
class QStackedWidget;

namespace bqs::shell {
class Desktop;
class Session;

class DesktopSettingsView final : public ShellWidget
{
    Q_OBJECT
public:
    DesktopSettingsView(Desktop *desktop, Session *session);
    QSize sizeHint() const override { return {640, 570}; }
    void refresh();
    //! Escape leaves an embedded file chooser before closing the settings.
    void escape();

Q_SIGNALS:
    void closeRequested();
    void dragStarted(const QPoint &position);
    void dragMoved(const QPoint &position);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    void updatePreview();
    Desktop *m_desktop;
    Session *m_session;
    QLineEdit *m_color;
    QLineEdit *m_image;
    QButtonGroup *m_mode;
    QCheckBox *m_icons;
    QListWidget *m_applications;
    QLabel *m_status;
    QLabel *m_preview;
    QStackedWidget *m_pages;
};
} // namespace bqs::shell
