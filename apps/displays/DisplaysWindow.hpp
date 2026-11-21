#pragma once

#include "settings/ScreenSettings.hpp"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTimer;

namespace bqs::preferences {

class DisplaysBackend;
class DisplayLayout;

/*!
 * Displays: resolution, refresh rate, UI scale and the layout of the displays,
 * after Haiku's preferences of the same name. Apply previews a configuration;
 * B.QS reverts it after a few seconds unless Keep confirms it, so a mode that
 * shows nothing undoes itself.
 */
class DisplaysWindow final : public QWidget
{
    Q_OBJECT
public:
    explicit DisplaysWindow(DisplaysBackend *backend, QWidget *parent = nullptr);

    //! What Apply would send.
    QList<settings::ScreenConfiguration> draft() const { return m_draft; }

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void refresh();
    void selectDisplay();
    void populateRates();
    void store();
    void updatePreviewState();

    DisplaysBackend *m_backend;
    QList<settings::Screen> m_screens;
    QList<settings::ScreenConfiguration> m_draft;
    DisplayLayout *m_layout = nullptr;
    QComboBox *m_displays = nullptr;
    QLabel *m_information = nullptr;
    QCheckBox *m_enabled = nullptr;
    QCheckBox *m_primary = nullptr;
    QComboBox *m_resolutions = nullptr;
    QComboBox *m_rates = nullptr;
    QSpinBox *m_dpi = nullptr;
    QSpinBox *m_x = nullptr;
    QSpinBox *m_y = nullptr;
    QWidget *m_editor = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_apply = nullptr;
    QPushButton *m_keep = nullptr;
    QPushButton *m_revert = nullptr;
    QTimer *m_countdown = nullptr;
    bool m_updating = false;
};

} // namespace bqs::preferences
