#include "shell/menu/LauncherView.hpp"

#include "shell/applications/ApplicationIcon.hpp"
#include "shell/menu/LauncherDelegates.hpp"

#include <QBoxLayout>
#include <QCoreApplication>
#include <QCursor>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QStandardItemModel>

namespace bqs::shell {
namespace {

constexpr int kLauncherWidth = 620;
constexpr int kLauncherHeight = 520;
constexpr int kLauncherHeaderHeight = 60;
constexpr int kLauncherFooterHeight = 48;
constexpr int kSidebarWidth = 190;

const QColor kLauncherBackground{ 248, 248, 250 };
const QColor kLauncherBorder{ 138, 141, 148 };

struct DynamicCategorySpec
{
    QString key;
    QString label;
    QString iconName;
    QIcon icon;
};

bool hasCategory(const MenuItem &item, const QString &key)
{
    return item.categories.contains(key, Qt::CaseInsensitive);
}

DynamicCategorySpec dynamicCategorySpec(const QString &key)
{
    DynamicCategorySpec spec;
    spec.key = key;

    if (key.compare(QLatin1String("Utility"), Qt::CaseInsensitive) == 0
        || key.compare(QLatin1String("Utilities"), Qt::CaseInsensitive) == 0) {
        spec.label = QCoreApplication::translate("bqs::shell::MenuView", "Utilities");
        spec.iconName = QStringLiteral("applications-utilities");
    } else if (key.compare(QLatin1String("Development"), Qt::CaseInsensitive) == 0) {
        spec.label = QCoreApplication::translate("bqs::shell::MenuView", "Development");
        spec.iconName = QStringLiteral("applications-development");
    } else if (key.compare(QLatin1String("Education"), Qt::CaseInsensitive) == 0) {
        spec.label = QCoreApplication::translate("bqs::shell::MenuView", "Education");
        spec.iconName = QStringLiteral("applications-education");
    } else if (key.compare(QLatin1String("Game"), Qt::CaseInsensitive) == 0
               || key.compare(QLatin1String("Games"), Qt::CaseInsensitive) == 0) {
        spec.label = QCoreApplication::translate("bqs::shell::MenuView", "Games");
        spec.iconName = QStringLiteral("applications-games");
    } else if (key.compare(QLatin1String("Graphics"), Qt::CaseInsensitive) == 0) {
        spec.label = QCoreApplication::translate("bqs::shell::MenuView", "Graphics");
        spec.iconName = QStringLiteral("applications-graphics");
    } else if (key.compare(QLatin1String("Network"), Qt::CaseInsensitive) == 0
               || key.compare(QLatin1String("Internet"), Qt::CaseInsensitive) == 0) {
        spec.label = QCoreApplication::translate("bqs::shell::MenuView", "Internet");
        spec.iconName = QStringLiteral("applications-internet");
    } else if (key.compare(QLatin1String("AudioVideo"), Qt::CaseInsensitive) == 0
               || key.compare(QLatin1String("Multimedia"), Qt::CaseInsensitive) == 0) {
        spec.label = QCoreApplication::translate("bqs::shell::MenuView", "Multimedia");
        spec.iconName = QStringLiteral("applications-multimedia");
    } else if (key.compare(QLatin1String("Audio"), Qt::CaseInsensitive) == 0) {
        spec.label = QCoreApplication::translate("bqs::shell::MenuView", "Audio");
        spec.iconName = QStringLiteral("applications-multimedia");
    } else if (key.compare(QLatin1String("Video"), Qt::CaseInsensitive) == 0) {
        spec.label = QCoreApplication::translate("bqs::shell::MenuView", "Video");
        spec.iconName = QStringLiteral("applications-multimedia");
    } else if (key.compare(QLatin1String("Office"), Qt::CaseInsensitive) == 0) {
        spec.label = QCoreApplication::translate("bqs::shell::MenuView", "Office");
        spec.iconName = QStringLiteral("applications-office");
    } else if (key.compare(QLatin1String("Science"), Qt::CaseInsensitive) == 0) {
        spec.label = QCoreApplication::translate("bqs::shell::MenuView", "Science & Math");
        spec.iconName = QStringLiteral("applications-science");
    } else if (key.compare(QLatin1String("Settings"), Qt::CaseInsensitive) == 0) {
        spec.label = QCoreApplication::translate("bqs::shell::MenuView", "Settings");
        spec.iconName = QStringLiteral("preferences-system");
    } else if (key.compare(QLatin1String("System"), Qt::CaseInsensitive) == 0) {
        spec.label = QCoreApplication::translate("bqs::shell::MenuView", "System");
        spec.iconName = QStringLiteral("applications-system");
    } else {
        QString formatted;
        formatted.reserve(key.size() + 4);
        for (int i = 0; i < key.size(); ++i) {
            const QChar ch = key.at(i);
            if (ch == QLatin1Char('-') || ch == QLatin1Char('_')) {
                formatted.append(QLatin1Char(' '));
            } else if (i > 0 && ch.isUpper() && !key.at(i - 1).isUpper() && key.at(i - 1) != QLatin1Char(' ')) {
                formatted.append(QLatin1Char(' '));
                formatted.append(ch);
            } else {
                formatted.append(ch);
            }
        }
        spec.label = formatted;

        const QString lower = key.toLower();
        const QString candidateApp = QStringLiteral("applications-") + lower;
        if (QIcon::hasThemeIcon(candidateApp)) {
            spec.iconName = candidateApp;
        } else if (QIcon::hasThemeIcon(lower)) {
            spec.iconName = lower;
        } else {
            const QString candidatePref = QStringLiteral("preferences-system-") + lower;
            if (QIcon::hasThemeIcon(candidatePref))
                spec.iconName = candidatePref;
            else
                spec.iconName = QStringLiteral("applications-other");
        }
    }

    if (!spec.iconName.isEmpty())
        spec.icon = themedIcon({spec.iconName, QStringLiteral("applications-other")});

    return spec;
}

QList<DynamicCategorySpec> dynamicCategorySpecs(const QList<MenuItem> &items)
{
    QList<QString> orderedKeys;
    QSet<QString> seenKeys;

    static const QStringList s_preferredOrder = {
        QStringLiteral("Utility"),
        QStringLiteral("Development"),
        QStringLiteral("Education"),
        QStringLiteral("Game"),
        QStringLiteral("Graphics"),
        QStringLiteral("Network"),
        QStringLiteral("AudioVideo"),
        QStringLiteral("Office"),
        QStringLiteral("Science"),
        QStringLiteral("Settings"),
        QStringLiteral("System"),
    };

    for (const QString &preferred : s_preferredOrder) {
        for (const MenuItem &item : items) {
            if (hasCategory(item, preferred)
                || (preferred == QLatin1String("AudioVideo")
                    && (hasCategory(item, QStringLiteral("Audio")) || hasCategory(item, QStringLiteral("Video"))))) {
                orderedKeys.append(preferred);
                seenKeys.insert(preferred.toLower());
                break;
            }
        }
    }

    QStringList extraKeys;
    for (const MenuItem &item : items) {
        for (const QString &cat : item.categories) {
            const QString trimmed = cat.trimmed();
            if (trimmed.isEmpty())
                continue;
            const QString lower = trimmed.toLower();
            if (lower == QLatin1String("qt") || lower == QLatin1String("gtk") || lower == QLatin1String("gnome")
                || lower == QLatin1String("kde") || lower == QLatin1String("xfce")
                || lower.startsWith(QLatin1String("x-"))) {
                continue;
            }
            if (!seenKeys.contains(lower)) {
                seenKeys.insert(lower);
                extraKeys.append(trimmed);
            }
        }
    }
    extraKeys.sort(Qt::CaseInsensitive);
    orderedKeys.append(extraKeys);

    QList<DynamicCategorySpec> specs;
    specs.reserve(orderedKeys.size());
    for (const QString &key : orderedKeys)
        specs.append(dynamicCategorySpec(key));
    return specs;
}

QString displayUserName()
{
    QString user = qEnvironmentVariable("USER");
    if (user.isEmpty())
        return QStringLiteral("B.QS");
    user[0] = user.at(0).toUpper();
    return user;
}

} // namespace

LauncherView::LauncherView(QWidget *parent) : QFrame(parent)
{
    setObjectName(QStringLiteral("launcherFrame"));
    setMouseTracking(true);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(1, 1, 1, 1);
    layout->setSpacing(0);

    // Header
    auto *headerWidget = new QWidget(this);
    headerWidget->setObjectName(QStringLiteral("headerWidget"));
    headerWidget->setFixedHeight(kLauncherHeaderHeight);
    headerWidget->setStyleSheet(QStringLiteral(
        "QWidget#headerWidget { background-color: #fcfcfd; border-bottom: 1px solid #cdcfd5; }"));
    auto *headerLayout = new QHBoxLayout(headerWidget);
    headerLayout->setContentsMargins(16, 0, 16, 0);
    headerLayout->setSpacing(12);

    m_avatarLabel = new QLabel(headerWidget);
    m_avatarLabel->setObjectName(QStringLiteral("avatarLabel"));
    m_avatarLabel->setFixedSize(34, 34);
    m_avatarLabel->setAlignment(Qt::AlignCenter);
    m_avatarLabel->setStyleSheet(QStringLiteral(
        "background-color: #2f679d; color: white; border-radius: 17px; font-weight: bold; font-size: 15px;"));
    m_avatarLabel->setText(displayUserName().left(1).toUpper());

    m_userLabel = new QLabel(displayUserName(), headerWidget);
    m_userLabel->setObjectName(QStringLiteral("userLabel"));
    m_userLabel->setStyleSheet(QStringLiteral("color: #1c1f24; font-weight: bold; font-size: 13px;"));
    m_userLabel->setFixedWidth(kSidebarWidth - 16 - 34 - 12 - 8);

    m_searchEdit = new QLineEdit(headerWidget);
    m_searchEdit->setObjectName(QStringLiteral("searchEdit"));
    m_searchEdit->setFixedHeight(34);
    m_searchEdit->setPlaceholderText(tr("Search applications…"));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setStyleSheet(QStringLiteral(
        "QLineEdit { background-color: white; border: 1px solid #2f679d; border-radius: 6px; padding: 0 10px; color: #1c1f24; font-size: 12px; }"
        "QLineEdit::placeholder { color: #5b6069; }"));

    headerLayout->addWidget(m_avatarLabel);
    headerLayout->addWidget(m_userLabel);
    headerLayout->addWidget(m_searchEdit);
    layout->addWidget(headerWidget);

    connect(m_searchEdit, &QLineEdit::textChanged, this, [this](const QString &text) {
        m_query = text;
        m_selectedCategory = 0;
        if (m_categoryModel->rowCount() > 0)
            m_categoryView->setCurrentIndex(m_categoryModel->index(0, 0));
        updateFilteredItems();
        update();
        emit needsUpdate();
    });

    // Content: Sidebar + Applications
    auto *contentWidget = new QWidget(this);
    contentWidget->setObjectName(QStringLiteral("contentWidget"));
    auto *contentLayout = new QHBoxLayout(contentWidget);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(0);

    m_categoryView = new QListView(contentWidget);
    m_categoryView->setObjectName(QStringLiteral("categoryView"));
    m_categoryView->setFixedWidth(kSidebarWidth);
    m_categoryView->setFrameShape(QFrame::NoFrame);
    m_categoryView->setMouseTracking(true);
    m_categoryView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_categoryView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_categoryView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_categoryView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_categoryView->setStyleSheet(QStringLiteral(
        "QListView { background-color: #f0f1f4; border: 0px; border-right: 1px solid #cdcfd5; }"));
    m_categoryModel = new QStandardItemModel(this);
    m_categoryView->setModel(m_categoryModel);
    m_categoryView->setItemDelegate(new CategoryItemDelegate(m_categoryView));
    contentLayout->addWidget(m_categoryView);

    m_appView = new QListView(contentWidget);
    m_appView->setObjectName(QStringLiteral("appView"));
    m_appView->setFrameShape(QFrame::NoFrame);
    m_appView->setMouseTracking(true);
    m_appView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_appView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_appView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_appView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_appView->setStyleSheet(QStringLiteral("QListView { background-color: #f8f8fa; border: 0px; }"));
    m_appModel = new QStandardItemModel(this);
    m_appView->setModel(m_appModel);
    m_appView->setItemDelegate(new AppItemDelegate(m_appView));
    contentLayout->addWidget(m_appView);

    layout->addWidget(contentWidget, 1);

    connect(m_categoryView->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex &current, const QModelIndex &) {
        if (current.isValid()) {
            m_selectedCategory = current.row();
            updateFilteredItems();
            update();
            emit needsUpdate();
        }
    });
    connect(m_categoryView, &QListView::clicked, this, [this](const QModelIndex &index) {
        if (index.isValid()) {
            m_selectedCategory = index.row();
            updateFilteredItems();
            update();
            emit needsUpdate();
        }
    });

    // Not QListView::activated as well: with a platform theme that activates
    // on a single click (Plasma's) one click would launch twice. Enter comes
    // through handleKey().
    connect(m_appView, &QListView::clicked, this, &LauncherView::onAppActivated);
    // A right-click asks for the item's menu - on release, like every B.QS
    // menu, so the opening click cannot also pick from it.
    m_appView->viewport()->installEventFilter(this);
    connect(m_categoryView->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        update();
        emit needsUpdate();
    });
    connect(m_appView->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        update();
        emit needsUpdate();
    });

    // Footer
    auto *footerWidget = new QWidget(this);
    footerWidget->setObjectName(QStringLiteral("footerWidget"));
    footerWidget->setFixedHeight(kLauncherFooterHeight);
    footerWidget->setStyleSheet(QStringLiteral(
        "QWidget#footerWidget { background-color: #f4f4f7; border-top: 1px solid #cdcfd5; }"));
    auto *footerLayout = new QHBoxLayout(footerWidget);
    footerLayout->setContentsMargins(16, 0, 16, 0);

    m_appTabLabel = new QLabel(tr("Applications"), footerWidget);
    m_appTabLabel->setStyleSheet(QStringLiteral(
        "color: #1c1f24; font-weight: bold; font-size: 13px; border-bottom: 3px solid #2f679d; padding-bottom: 4px;"));
    footerLayout->addWidget(m_appTabLabel);
    footerLayout->addStretch(1);

    m_quitButton = new QPushButton(tr("Quit B.QS"), footerWidget);
    m_quitButton->setObjectName(QStringLiteral("quitButton"));
    m_quitButton->setFixedSize(116, 32);
    m_quitButton->setStyleSheet(QStringLiteral(
        "QPushButton { background-color: transparent; border: 1px solid #8a8d94; border-radius: 4px; color: #1c1f24; font-weight: bold; padding: 4px 12px; }"
        "QPushButton:hover { background-color: #e8eef6; border-color: #2f679d; }"
        "QPushButton:pressed { background-color: #dce7f4; }"));
    footerLayout->addWidget(m_quitButton);
    layout->addWidget(footerWidget);

    connect(m_quitButton, &QPushButton::clicked, this, [this] { emit triggered(-2); });
}

void LauncherView::setItems(const QList<MenuItem> &items)
{
    m_items = items;
    m_searchEdit->blockSignals(true);
    m_searchEdit->clear();
    m_searchEdit->blockSignals(false);
    m_query.clear();
    m_selectedCategory = 0;

    rebuildCategories();

    m_categoryModel->clear();
    for (int i = 0; i < m_categories.size(); ++i) {
        const Category &cat = m_categories.at(i);
        auto *catItem = new QStandardItem(cat.label);
        catItem->setIcon(cat.icon);
        catItem->setData(cat.key, Qt::UserRole);
        m_categoryModel->appendRow(catItem);
    }
    if (m_categoryModel->rowCount() > 0)
        m_categoryView->setCurrentIndex(m_categoryModel->index(0, 0));

    updateFilteredItems();
    update();
    emit needsUpdate();
}

void LauncherView::setMenuCategories(const QList<DesktopMenuCategory> &categories)
{
    m_menuCategories = categories;
    rebuildCategories();

    m_categoryModel->clear();
    for (int i = 0; i < m_categories.size(); ++i) {
        const Category &cat = m_categories.at(i);
        auto *catItem = new QStandardItem(cat.label);
        catItem->setIcon(cat.icon);
        catItem->setData(cat.key, Qt::UserRole);
        m_categoryModel->appendRow(catItem);
    }
    if (m_categoryModel->rowCount() > 0)
        m_categoryView->setCurrentIndex(m_categoryModel->index(0, 0));

    updateFilteredItems();
    update();
    emit needsUpdate();
}

QSize LauncherView::preferredSize() const
{
    return QSize(kLauncherWidth, kLauncherHeight);
}

QSize LauncherView::sizeHint() const
{
    return preferredSize();
}

void LauncherView::clearHighlight()
{
    const QModelIndex first = m_appModel->rowCount() > 0
                    && m_appModel->item(0)->data(Qt::UserRole).toInt() >= 0
            ? m_appModel->index(0, 0)
            : QModelIndex();
    if (m_appView->currentIndex() != first)
        m_appView->setCurrentIndex(first);
}

void LauncherView::resetSearch()
{
    if (!m_searchEdit->text().isEmpty())
        m_searchEdit->clear();
}

bool LauncherView::handleKey(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        emit dismissed();
        return true;
    }

    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        const QModelIndex current = m_appView->currentIndex();
        if (current.isValid())
            onAppActivated(current);
        return true;
    }

    if (event->key() == Qt::Key_Menu || (event->key() == Qt::Key_F10 && event->modifiers() == Qt::ShiftModifier)) {
        const QModelIndex current = m_appView->currentIndex();
        const int id = current.isValid() ? current.data(Qt::UserRole).toInt() : -1;
        if (id >= 0) {
            const QRect item = m_appView->visualRect(current);
            emit contextMenuRequested(id, m_appView->viewport()->mapTo(this, item.center()));
        }
        return true;
    }

    if (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down
        || event->key() == Qt::Key_PageUp || event->key() == Qt::Key_PageDown) {
        const int count = m_appModel->rowCount();
        if (count == 0)
            return true;
        int row = m_appView->currentIndex().row();
        if (row < 0)
            row = 0;
        const int direction = (event->key() == Qt::Key_Up || event->key() == Qt::Key_PageUp) ? -1 : 1;
        const int distance = (event->key() == Qt::Key_PageUp || event->key() == Qt::Key_PageDown) ? 6 : 1;
        row = qBound(0, row + direction * distance, count - 1);
        m_appView->setCurrentIndex(m_appModel->index(row, 0));
        m_appView->scrollTo(m_appModel->index(row, 0));
        update();
        emit needsUpdate();
        return true;
    }

    if (event->key() == Qt::Key_Backspace) {
        QString text = m_searchEdit->text();
        if (!text.isEmpty()) {
            text.chop(1);
            m_searchEdit->setText(text);
        }
        return true;
    }

    if (!(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
        const QString entered = event->text();
        if (!entered.isEmpty() && entered.front().isPrint()) {
            m_searchEdit->setText(m_searchEdit->text() + entered);
            return true;
        }
    }

    return false;
}

bool LauncherView::scroll(int angleDelta, const QPoint &localPos)
{
    if (angleDelta == 0)
        return false;

    QListView *targetView = nullptr;
    if (!localPos.isNull()) {
        targetView = localPos.x() < kSidebarWidth ? m_categoryView : m_appView;
    } else {
        const QPoint mousePos = mapFromGlobal(QCursor::pos());
        targetView = mousePos.x() < kSidebarWidth ? m_categoryView : m_appView;
    }
    if (!targetView || !targetView->verticalScrollBar())
        return false;

    QScrollBar *bar = targetView->verticalScrollBar();
    const int step = bar->singleStep() * (angleDelta > 0 ? -1 : 1) * qMax(1, qAbs(angleDelta) / 120);
    const int prev = bar->value();
    bar->setValue(bar->value() + step);
    const bool changed = (bar->value() != prev);
    if (changed) {
        update();
        emit needsUpdate();
    }
    return changed;
}

void LauncherView::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setPen(QPen(kLauncherBorder, 1));
    painter.setBrush(kLauncherBackground);
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
}

void LauncherView::handleMouseMove(const QPoint &pos)
{
    const QPoint viewportPos = m_appView->viewport()->mapFrom(this, pos);
    if (m_appView->viewport()->rect().contains(viewportPos)) {
        const QModelIndex index = m_appView->indexAt(viewportPos);
        if (index.isValid() && index.data(Qt::UserRole).toInt() >= 0) {
            if (m_appView->currentIndex() != index) {
                m_appView->setCurrentIndex(index);
            }
        }
    }
}

void LauncherView::handleMouseRelease(const QPoint &pos)
{
    const QPoint appViewportPos = m_appView->viewport()->mapFrom(this, pos);
    if (m_appView->viewport()->rect().contains(appViewportPos)) {
        const QModelIndex index = m_appView->indexAt(appViewportPos);
        if (index.isValid()) {
            onAppActivated(index);
            return;
        }
    }

    const QPoint catViewportPos = m_categoryView->viewport()->mapFrom(this, pos);
    if (m_categoryView->viewport()->rect().contains(catViewportPos)) {
        const QModelIndex index = m_categoryView->indexAt(catViewportPos);
        if (index.isValid()) {
            m_selectedCategory = index.row();
            m_categoryView->setCurrentIndex(index);
            updateFilteredItems();
            update();
            emit needsUpdate();
            return;
        }
    }

    const QPoint quitPos = m_quitButton->mapFrom(this, pos);
    if (m_quitButton->rect().contains(quitPos)) {
        emit triggered(-2);
        return;
    }
}

bool LauncherView::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_appView->viewport() && event->type() == QEvent::MouseButtonRelease) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::RightButton) {
            const QPoint position = mouse->position().toPoint();
            const QModelIndex index = m_appView->indexAt(position);
            const int id = index.isValid() ? index.data(Qt::UserRole).toInt() : -1;
            if (id >= 0) {
                m_appView->setCurrentIndex(index);
                emit contextMenuRequested(id, m_appView->viewport()->mapTo(this, position));
            }
            return true;
        }
    }
    return QFrame::eventFilter(watched, event);
}

void LauncherView::mouseReleaseEvent(QMouseEvent *event)
{
    handleMouseRelease(event->position().toPoint());
}

void LauncherView::onAppActivated(const QModelIndex &index)
{
    if (!index.isValid())
        return;
    const int id = index.data(Qt::UserRole).toInt();
    if (id >= 0)
        emit triggered(id);
}

void LauncherView::updateFilteredItems()
{
    m_appModel->clear();
    const QList<int> filtered = filteredLauncherItems();
    for (int index : filtered) {
        const MenuItem &item = m_items.at(index);
        auto *modelItem = new QStandardItem(item.label);
        modelItem->setIcon(item.icon);
        modelItem->setData(item.description, Qt::UserRole + 1);
        modelItem->setData(item.id, Qt::UserRole);
        modelItem->setData(index, Qt::UserRole + 2);
        m_appModel->appendRow(modelItem);
    }
    if (m_appModel->rowCount() > 0) {
        m_appView->setCurrentIndex(m_appModel->index(0, 0));
    } else {
        auto *emptyItem = new QStandardItem(tr("No matching applications found"));
        emptyItem->setEnabled(false);
        emptyItem->setSelectable(false);
        emptyItem->setData(-1, Qt::UserRole);
        m_appModel->appendRow(emptyItem);
    }
}

QList<int> LauncherView::filteredLauncherItems() const
{
    QList<int> result;
    const QString category = m_selectedCategory >= 0 && m_selectedCategory < m_categories.size()
            ? m_categories.at(m_selectedCategory).key
            : QStringLiteral("*");
    const QSet<QString> categoryAppIds = m_selectedCategory >= 0 && m_selectedCategory < m_categories.size()
            ? m_categories.at(m_selectedCategory).appIds
            : QSet<QString>{};

    for (int index = 0; index < m_items.size(); ++index) {
        const MenuItem &item = m_items.at(index);
        bool categoryMatches = false;
        if (category == QLatin1String("*")) {
            categoryMatches = true;
        } else if (!categoryAppIds.isEmpty()) {
            const QString idKey = !item.desktopId.isEmpty() ? item.desktopId : QString::number(item.id);
            categoryMatches = categoryAppIds.contains(idKey)
                    || (!item.desktopId.isEmpty() && categoryAppIds.contains(item.desktopId));
        } else {
            categoryMatches = hasCategory(item, category);
        }
        if (!categoryMatches)
            continue;
        if (!m_query.isEmpty()) {
            const QString searchable = item.label + QLatin1Char(' ') + item.description + QLatin1Char(' ')
                    + item.keywords.join(QLatin1Char(' '));
            if (!searchable.contains(m_query, Qt::CaseInsensitive))
                continue;
        }
        result.append(index);
    }
    return result;
}

void LauncherView::rebuildCategories()
{
    m_categories.clear();
    m_categories.append(
            { QStringLiteral("*"), tr("All applications"), themedIcon({QStringLiteral("view-app-grid"), QStringLiteral("applications-all"),
                                                                    QStringLiteral("view-grid")}), {} });

    if (!m_menuCategories.isEmpty()) {
        QSet<QString> allocatedAppIds;
        auto addCategoryTree = [this, &allocatedAppIds](auto &self, const DesktopMenuCategory &cat) -> void {
            QSet<QString> allAppIds = cat.appIds;
            for (const DesktopMenuCategory &sub : cat.subcategories)
                allAppIds.unite(sub.appIds);

            bool hasApp = false;
            for (int i = 0; i < m_items.size(); ++i) {
                const MenuItem &item = m_items.at(i);
                const QString idKey = !item.desktopId.isEmpty() ? item.desktopId : QString::number(item.id);
                if (allAppIds.contains(item.desktopId) || allAppIds.contains(idKey)
                    || hasCategory(item, cat.key) || hasCategory(item, cat.name)) {
                    hasApp = true;
                    allocatedAppIds.insert(idKey);
                    allAppIds.insert(idKey);
                }
            }

            if (hasApp) {
                m_categories.append(Category{ cat.key, cat.title, cat.icon, allAppIds });
            }

            for (const DesktopMenuCategory &sub : cat.subcategories)
                self(self, sub);
        };

        for (const DesktopMenuCategory &cat : m_menuCategories)
            addCategoryTree(addCategoryTree, cat);

        bool hasOther = false;
        QSet<QString> otherIds;
        for (int i = 0; i < m_items.size(); ++i) {
            const MenuItem &item = m_items.at(i);
            const QString idKey = !item.desktopId.isEmpty() ? item.desktopId : QString::number(item.id);
            if (!allocatedAppIds.contains(idKey)) {
                hasOther = true;
                otherIds.insert(idKey);
            }
        }
        if (hasOther) {
            m_categories.append({ QStringLiteral("Other"), tr("Other"),
                                  themedIcon({QStringLiteral("applications-other")}), otherIds });
        }
        return;
    }

    const QList<DynamicCategorySpec> specs = dynamicCategorySpecs(m_items);
    QSet<QString> allocatedAppIds;

    for (const DynamicCategorySpec &spec : specs) {
        QSet<QString> appIds;
        for (int i = 0; i < m_items.size(); ++i) {
            const MenuItem &item = m_items.at(i);
            if (hasCategory(item, spec.key)
                || (spec.key.compare(QLatin1String("AudioVideo"), Qt::CaseInsensitive) == 0
                    && (hasCategory(item, QStringLiteral("Audio")) || hasCategory(item, QStringLiteral("Video"))))) {
                const QString idKey = !item.desktopId.isEmpty() ? item.desktopId : QString::number(item.id);
                appIds.insert(idKey);
                allocatedAppIds.insert(idKey);
            }
        }
        if (!appIds.isEmpty()) {
            m_categories.append(Category{ spec.key, spec.label, spec.icon, appIds });
        }
    }

    bool hasOther = false;
    QSet<QString> otherIds;
    for (int i = 0; i < m_items.size(); ++i) {
        const MenuItem &item = m_items.at(i);
        const QString idKey = !item.desktopId.isEmpty() ? item.desktopId : QString::number(item.id);
        if (!allocatedAppIds.contains(idKey)) {
            hasOther = true;
            otherIds.insert(idKey);
        }
    }
    if (hasOther) {
        m_categories.append({ QStringLiteral("Other"), tr("Other"),
                              themedIcon({QStringLiteral("applications-other")}), otherIds });
    }
}

} // namespace bqs::shell
