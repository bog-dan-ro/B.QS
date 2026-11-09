#pragma once

#include "platform/DisplayManager.hpp"
#include "shell/ShellWidget.hpp"

class QCheckBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSpinBox;

namespace bqs::shell {

class DisplayLayout;

class DisplaySettingsView final : public ShellWidget
{
    Q_OBJECT
public:
    explicit DisplaySettingsView(platform::DisplayManager *manager);
    QSize sizeHint() const override { return {760, 660}; }
    void refresh();

Q_SIGNALS:
    void closeRequested();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void selectDisplay();
    void populateRates();
    void store();
    void updatePreview();
    platform::DisplayManager *m_manager;
    platform::DisplayManager::Configurations m_draft;
    QListWidget *m_displays;
    QListWidget *m_resolutions;
    QListWidget *m_rates;
    QCheckBox *m_enabled;
    QCheckBox *m_primary;
    QSpinBox *m_dpi;
    QSpinBox *m_x;
    QSpinBox *m_y;
    QLabel *m_status;
    QLabel *m_information;
    QPushButton *m_apply;
    QPushButton *m_keep;
    QPushButton *m_revert;
    QWidget *m_editor;
    DisplayLayout *m_layout;
    bool m_updating = false;
};

} // namespace bqs::shell
