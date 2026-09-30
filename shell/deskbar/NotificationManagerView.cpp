#include "shell/deskbar/NotificationManagerView.hpp"

#include "decorations/BeLook.hpp"
#include "shell/notifications/NotificationIcon.hpp"

#include <QBoxLayout>
#include <QCheckBox>
#include <QDateTime>
#include <QFile>
#include <QFrame>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>

namespace bqs::shell {

NotificationManagerView::NotificationManagerView(notifications::NotificationService *service, QWidget *parent)
    : ShellWidget(parent)
{
    setObjectName(QStringLiteral("notificationManagerView"));
    setFocusPolicy(Qt::StrongFocus);
    resize(390, 490);

    setupUi();
    setService(service ? service : notifications::NotificationService::instance());
}

QSize NotificationManagerView::sizeHint() const
{
    return QSize(390, 490);
}

void NotificationManagerView::setService(notifications::NotificationService *service)
{
    if (m_service == service)
        return;

    if (m_service)
        m_service->disconnect(this);

    m_service = service;

    if (m_service) {
        connect(m_service, &notifications::NotificationService::notificationAdded, this, &NotificationManagerView::refresh);
        connect(m_service, &notifications::NotificationService::notificationUpdated, this, &NotificationManagerView::refresh);
        connect(m_service, &notifications::NotificationService::notificationClosed, this, &NotificationManagerView::refresh);
        connect(m_service, &notifications::NotificationService::notificationsCleared, this, &NotificationManagerView::refresh);
        connect(m_service, &notifications::NotificationService::doNotDisturbChanged, this, [this](bool) {
            updateDndState();
        });
    }

    updateDndState();
    refresh();
}

void NotificationManagerView::setupUi()
{
    auto *rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(6, 6, 6, 6);
    rootLayout->setSpacing(6);

    // 1. Top Header: [<] Back/Close + Title "Notifications" + "Clear all"
    auto *headerLayout = new QHBoxLayout();
    headerLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->setSpacing(8);

    m_closeButton = new QPushButton(QStringLiteral("<"), this);
    m_closeButton->setFixedSize(24, 24);
    m_closeButton->setToolTip(tr("Close"));
    connect(m_closeButton, &QPushButton::clicked, this, &NotificationManagerView::closeRequested);
    headerLayout->addWidget(m_closeButton);

    m_titleLabel = new QLabel(tr("Notifications"), this);
    QFont titleFont = font();
    titleFont.setBold(true);
    titleFont.setPointSize(titleFont.pointSize() + 2);
    m_titleLabel->setFont(titleFont);
    headerLayout->addWidget(m_titleLabel);

    headerLayout->addStretch(1);

    m_clearAllButton = new QPushButton(tr("Clear all"), this);
    m_clearAllButton->setFixedHeight(24);
    m_clearAllButton->setEnabled(false);
    connect(m_clearAllButton, &QPushButton::clicked, this, [this] {
        if (m_service)
            m_service->clearAll();
    });
    headerLayout->addWidget(m_clearAllButton);

    rootLayout->addLayout(headerLayout);

    // 2. Sub-header: Do Not Disturb toggle
    auto *dndLayout = new QHBoxLayout();
    dndLayout->setContentsMargins(4, 2, 4, 4);
    dndLayout->setSpacing(6);

    m_dndIconLabel = new QLabel(this);
    m_dndIconLabel->setPixmap(notifications::NotificationIcon::bellPixmap(true, 0.0, false, 18, look::dimmedText()));
    dndLayout->addWidget(m_dndIconLabel);

    m_dndCheck = new QCheckBox(tr("Do not disturb"), this);
    connect(m_dndCheck, &QCheckBox::toggled, this, [this](bool checked) {
        if (!m_updating && m_service)
            m_service->setDoNotDisturb(checked);
    });
    dndLayout->addWidget(m_dndCheck);
    dndLayout->addStretch(1);

    rootLayout->addLayout(dndLayout);

    // 3. Scroll Area with cards
    m_scrollArea = new QScrollArea(this);
    m_scrollArea->setWidgetResizable(true);
    m_scrollArea->setFrameShape(QFrame::NoFrame);
    m_scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    m_contentWidget = new QWidget(m_scrollArea);
    m_cardsLayout = new QVBoxLayout(m_contentWidget);
    m_cardsLayout->setContentsMargins(2, 2, 4, 4);
    m_cardsLayout->setSpacing(6);

    m_emptyLabel = new QLabel(tr("No notifications"), m_contentWidget);
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    QFont emptyFont = font();
    emptyFont.setItalic(true);
    m_emptyLabel->setFont(emptyFont);
    m_emptyLabel->setStyleSheet(QStringLiteral("color: #777777; padding: 40px;"));
    m_cardsLayout->addWidget(m_emptyLabel);

    m_cardsLayout->addStretch(1);
    m_scrollArea->setWidget(m_contentWidget);
    rootLayout->addWidget(m_scrollArea);
}

void NotificationManagerView::updateDndState()
{
    m_updating = true;
    const bool dnd = m_service ? m_service->doNotDisturb() : false;
    if (m_dndCheck && m_dndCheck->isChecked() != dnd)
        m_dndCheck->setChecked(dnd);
    if (m_dndIconLabel)
        m_dndIconLabel->setPixmap(notifications::NotificationIcon::bellPixmap(dnd, 0.0, false, 18, dnd ? QColor(215, 35, 35) : look::dimmedText()));
    m_updating = false;
}

QString NotificationManagerView::formatRelativeTime(const QDateTime &dateTime) const
{
    if (!dateTime.isValid())
        return QString();

    const qint64 secs = qMax<qint64>(0, dateTime.secsTo(QDateTime::currentDateTime()));
    if (secs < 60)
        return tr("Just now");

    const qint64 mins = secs / 60;
    if (mins == 1)
        return tr("1 minute ago");
    if (mins < 60)
        return tr("%1 minutes ago").arg(mins);

    const qint64 hours = mins / 60;
    if (hours == 1)
        return tr("1 hour ago");
    if (hours < 24)
        return tr("%1 hours ago").arg(hours);

    const qint64 days = hours / 24;
    if (days == 1)
        return tr("Yesterday");
    return tr("%1 days ago").arg(days);
}

void NotificationManagerView::refresh()
{
    for (const CardRow &row : m_cardRows)
        delete row.widget;
    m_cardRows.clear();

    if (!m_service) {
        m_emptyLabel->show();
        m_clearAllButton->setEnabled(false);
        return;
    }

    const QList<notifications::DesktopNotification> notifs = m_service->notifications();
    m_emptyLabel->setVisible(notifs.isEmpty());
    m_clearAllButton->setEnabled(!notifs.isEmpty());

    // Mark as read when opened/refreshed
    m_service->markAllRead();

    // Show newest first
    for (auto it = notifs.crbegin(); it != notifs.crend(); ++it) {
        const notifications::DesktopNotification &notif = *it;
        CardRow row;
        row.id = notif.id;

        row.widget = new QWidget(m_contentWidget);
        row.widget->setObjectName(QStringLiteral("notificationCard"));
        row.widget->setStyleSheet(QStringLiteral(
            "#notificationCard { background: #fdfdfd; border: 1px solid #bfbfbf; border-radius: 4px; }"
        ));

        auto *vbox = new QVBoxLayout(row.widget);
        vbox->setContentsMargins(8, 6, 8, 6);
        vbox->setSpacing(4);

        // Header: App icon + App name + Timestamp + Dismiss button
        auto *headerLine = new QHBoxLayout();
        headerLine->setContentsMargins(0, 0, 0, 0);
        headerLine->setSpacing(6);

        QIcon icon;
        if (!notif.appIcon.isEmpty()) {
            if (QFile::exists(notif.appIcon))
                icon = QIcon(notif.appIcon);
            else
                icon = QIcon::fromTheme(notif.appIcon);
        }
        if (icon.isNull() && !notif.appName.isEmpty())
            icon = QIcon::fromTheme(notif.appName.toLower());
        if (icon.isNull())
            icon = notifications::NotificationIcon::bellIcon(false, false, false, 16);

        auto *iconLabel = new QLabel(row.widget);
        iconLabel->setPixmap(icon.pixmap(16, 16));
        headerLine->addWidget(iconLabel);

        const QString appText = notif.appName.isEmpty() ? tr("Application") : notif.appName;
        auto *appNameLabel = new QLabel(appText, row.widget);
        QFont appFont = font();
        appFont.setBold(true);
        appNameLabel->setFont(appFont);
        headerLine->addWidget(appNameLabel);

        headerLine->addStretch(1);

        const QString timeStr = formatRelativeTime(notif.timestamp);
        if (!timeStr.isEmpty()) {
            auto *timeLabel = new QLabel(timeStr, row.widget);
            timeLabel->setStyleSheet(QStringLiteral("color: #777777; font-size: 11px;"));
            headerLine->addWidget(timeLabel);
        }

        auto *dismissBtn = new QToolButton(row.widget);
        dismissBtn->setText(QStringLiteral("✕"));
        dismissBtn->setAutoRaise(true);
        dismissBtn->setToolTip(tr("Dismiss"));
        connect(dismissBtn, &QToolButton::clicked, this, [this, id = notif.id] {
            if (m_service)
                m_service->closeNotification(id, notifications::CloseReason::DismissedByUser);
        });
        headerLine->addWidget(dismissBtn);

        vbox->addLayout(headerLine);

        // Summary
        if (!notif.summary.isEmpty()) {
            auto *summaryLabel = new QLabel(notif.summary, row.widget);
            QFont sumFont = font();
            sumFont.setBold(true);
            summaryLabel->setFont(sumFont);
            summaryLabel->setWordWrap(true);
            vbox->addWidget(summaryLabel);
        }

        // Body
        if (!notif.body.isEmpty()) {
            auto *bodyLabel = new QLabel(notif.body, row.widget);
            bodyLabel->setWordWrap(true);
            vbox->addWidget(bodyLabel);
        }

        // Actions
        if (!notif.actions.isEmpty()) {
            auto *actionsLine = new QHBoxLayout();
            actionsLine->setContentsMargins(0, 4, 0, 0);
            actionsLine->setSpacing(6);
            actionsLine->addStretch(1);

            for (const auto &action : notif.actions) {
                auto *actBtn = new QPushButton(action.text, row.widget);
                actBtn->setFixedHeight(24);
                connect(actBtn, &QPushButton::clicked, this, [this, id = notif.id, key = action.key] {
                    if (m_service)
                        m_service->invokeAction(id, key);
                });
                actionsLine->addWidget(actBtn);
            }
            vbox->addLayout(actionsLine);
        }

        // Insert before trailing stretch
        m_cardsLayout->insertWidget(m_cardsLayout->count() - 1, row.widget);
        m_cardRows.append(row);
    }
}

void NotificationManagerView::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        emit closeRequested();
        event->accept();
        return;
    }
    ShellWidget::keyPressEvent(event);
}

void NotificationManagerView::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    const QRect f = rect();

    painter.fillRect(f, look::panel());
    painter.fillRect(QRect(f.left(), f.top(), f.width(), 1), look::frameEdge());
    painter.fillRect(QRect(f.left(), f.top(), 1, f.height()), look::frameEdge());
    painter.fillRect(QRect(f.left(), f.bottom(), f.width(), 1), look::frameEdge());
    painter.fillRect(QRect(f.right(), f.top(), 1, f.height()), look::frameEdge());

    painter.fillRect(QRect(f.left() + 1, f.top() + 1, f.width() - 2, 1), look::menuInnerLight());
    painter.fillRect(QRect(f.left() + 1, f.top() + 1, 1, f.height() - 2), look::menuInnerLight());
    painter.fillRect(QRect(f.left() + 1, f.bottom() - 1, f.width() - 2, 1), look::menuInnerShadow());
    painter.fillRect(QRect(f.right() - 1, f.top() + 1, 1, f.height() - 2), look::menuInnerShadow());
}

} // namespace bqs::shell
