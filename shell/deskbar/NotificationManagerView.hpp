#pragma once

#include "shell/ShellWidget.hpp"
#include "shell/notifications/NotificationService.hpp"

#include <QList>
#include <QPointer>

class QCheckBox;
class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

namespace bqs::shell {

class NotificationManagerView final : public ShellWidget
{
    Q_OBJECT

public:
    explicit NotificationManagerView(notifications::NotificationService *service = nullptr,
                                    QWidget *parent = nullptr);
    ~NotificationManagerView() override = default;

    QSize sizeHint() const override;

    notifications::NotificationService *service() const { return m_service; }
    void setService(notifications::NotificationService *service);

    void refresh();

Q_SIGNALS:
    void closeRequested();

protected:
    void paintEvent(QPaintEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    struct CardRow
    {
        uint32_t id = 0;
        QWidget *widget = nullptr;
    };

    void setupUi();
    void updateDndState();
    QString formatRelativeTime(const QDateTime &dateTime) const;

    QPointer<notifications::NotificationService> m_service;

    // Header
    QPushButton *m_closeButton = nullptr;
    QLabel *m_titleLabel = nullptr;
    QPushButton *m_clearAllButton = nullptr;

    // Sub-header DND
    QLabel *m_dndIconLabel = nullptr;
    QCheckBox *m_dndCheck = nullptr;

    // Content
    QScrollArea *m_scrollArea = nullptr;
    QWidget *m_contentWidget = nullptr;
    QVBoxLayout *m_cardsLayout = nullptr;
    QLabel *m_emptyLabel = nullptr;
    QList<CardRow> m_cardRows;

    bool m_updating = false;
};

} // namespace bqs::shell
