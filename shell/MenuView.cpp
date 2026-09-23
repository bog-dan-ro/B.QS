#include "shell/MenuView.hpp"

#include "decorations/BeLook.hpp"
#include "shell/applications/ApplicationIcon.hpp"

#include <QFontMetrics>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>

#include <QCoreApplication>

namespace bqs::shell {
namespace {

constexpr int kFrameWidth = 2;
constexpr int kTextMargin = 14;
constexpr int kRightMargin = 20;
constexpr int kSeparatorHeight = 7;
constexpr int kPopupIconSize = 16;
constexpr int kLeadingSlotWidth = 22;

constexpr int kLauncherWidth = 620;
constexpr int kLauncherHeight = 520;
constexpr int kLauncherHeaderHeight = 60;
constexpr int kLauncherFooterHeight = 48;
constexpr int kSidebarWidth = 190;
constexpr int kCategoryTop = 66;
constexpr int kCategoryHeight = 30;
constexpr int kListTop = 68;
constexpr int kLauncherItemHeight = 52;
constexpr int kLauncherIconSize = 34;

const QColor kLauncherBackground{ 248, 248, 250 };
const QColor kLauncherHeader{ 252, 252, 253 };
const QColor kLauncherSidebar{ 240, 241, 244 };
const QColor kLauncherFooter{ 244, 244, 247 };
const QColor kLauncherBorder{ 138, 141, 148 };
const QColor kLauncherDivider{ 205, 207, 213 };
const QColor kLauncherSelection{ 220, 231, 244 };
const QColor kLauncherHover{ 232, 238, 246 };
const QColor kLauncherAccent{ 47, 103, 157 };
const QColor kLauncherText{ 28, 31, 36 };
const QColor kLauncherSecondaryText{ 91, 96, 105 };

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
        spec.icon = applicationIcon(spec.iconName);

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

MenuView::MenuView(QWidget *parent) : ShellWidget(parent)
{
    setMouseTracking(true);
    m_itemHeight = qMax(20, QFontMetrics(font()).height() + 6);
}

void MenuView::setItems(const QList<MenuItem> &items)
{
    m_mode = Mode::Popup;
    m_items = items;
    m_highlight = -1;
    m_hoverCategory = -1;
    m_hoverLauncherItem = -1;
    invalidate();
}

void MenuView::setLauncherItems(const QList<MenuItem> &items)
{
    m_mode = Mode::Launcher;
    m_items = items;
    m_query.clear();
    m_selectedCategory = 0;
    m_scrollOffset = 0;
    m_categoryScrollOffset = 0;
    m_hoverCategory = -1;
    m_hoverLauncherItem = -1;
    rebuildCategories();
    const QList<int> filtered = filteredLauncherItems();
    m_highlight = filtered.isEmpty() ? -1 : filtered.first();
    invalidate();
}

void MenuView::setMenuCategories(const QList<DesktopMenuCategory> &categories)
{
    m_menuCategories = categories;
    if (m_mode == Mode::Launcher) {
        rebuildCategories();
        const QList<int> filtered = filteredLauncherItems();
        m_highlight = filtered.isEmpty() ? -1 : filtered.first();
        invalidate();
    }
}

QSize MenuView::preferredSize() const
{
    if (m_mode == Mode::Launcher)
        return QSize(kLauncherWidth, kLauncherHeight);

    const QFontMetrics metrics(font());
    int width = 0;
    int height = 2 * kFrameWidth;
    bool hasLeadingItems = false;
    for (const MenuItem &item : m_items) {
        if (item.separator) {
            height += kSeparatorHeight;
            continue;
        }
        width = qMax(width, metrics.horizontalAdvance(item.label));
        hasLeadingItems |= item.checked || !item.icon.isNull();
        height += m_itemHeight;
    }
    return QSize(width + kTextMargin + (hasLeadingItems ? kLeadingSlotWidth : 0) + kRightMargin + 2 * kFrameWidth,
                 height);
}

void MenuView::clearHighlight()
{
    if (m_mode == Mode::Popup) {
        setHighlight(-1);
        return;
    }
    m_hoverCategory = -1;
    m_hoverLauncherItem = -1;
    const QList<int> filtered = filteredLauncherItems();
    m_highlight = filtered.isEmpty() ? -1 : filtered.first();
    invalidate();
}

bool MenuView::handleKey(QKeyEvent *event)
{
    if (m_mode == Mode::Popup) {
        switch (event->key()) {
        case Qt::Key_Up:
            setHighlight(nextSelectable(m_highlight, -1));
            return true;
        case Qt::Key_Down:
            setHighlight(nextSelectable(m_highlight, 1));
            return true;
        case Qt::Key_Escape:
            emit dismissed();
            return true;
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Space:
            if (m_highlight >= 0 && m_highlight < m_items.size())
                emit triggered(m_items.at(m_highlight).id);
            else
                emit dismissed();
            return true;
        default:
            return false;
        }
    }

    if (event->key() == Qt::Key_Escape) {
        emit dismissed();
        return true;
    }

    if (event->key() == Qt::Key_Backspace) {
        if (!m_query.isEmpty()) {
            m_query.chop(1);
            m_selectedCategory = 0;
            m_scrollOffset = 0;
            ensureLauncherHighlightVisible();
            invalidate();
        }
        return true;
    }

    const QList<int> filtered = filteredLauncherItems();
    if (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down || event->key() == Qt::Key_PageUp
        || event->key() == Qt::Key_PageDown) {
        if (filtered.isEmpty())
            return true;
        int position = filtered.indexOf(m_highlight);
        if (position < 0)
            position = 0;
        const int direction = event->key() == Qt::Key_Up || event->key() == Qt::Key_PageUp ? -1 : 1;
        const int distance = event->key() == Qt::Key_PageUp || event->key() == Qt::Key_PageDown ? 6 : 1;
        position = qBound(0, position + direction * distance, filtered.size() - 1);
        m_highlight = filtered.at(position);
        ensureLauncherHighlightVisible();
        invalidate();
        return true;
    }

    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        if (m_highlight >= 0 && m_highlight < m_items.size())
            emit triggered(m_items.at(m_highlight).id);
        return true;
    }

    if (!(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
        const QString entered = event->text();
        if (!entered.isEmpty() && entered.front().isPrint()) {
            m_query += entered;
            m_selectedCategory = 0;
            m_scrollOffset = 0;
            ensureLauncherHighlightVisible();
            invalidate();
            return true;
        }
    }
    return false;
}

bool MenuView::scroll(int angleDelta)
{
    if (m_mode != Mode::Launcher || angleDelta == 0)
        return false;

    const QPoint mousePos = mapFromGlobal(QCursor::pos());
    const int steps = qMax(1, qAbs(angleDelta) / 120);

    if (mousePos.x() < kSidebarWidth) {
        const int visibleCategories = qMax(1, (height() - kLauncherFooterHeight - kCategoryTop) / kCategoryHeight);
        const int maxScroll = qMax(0, m_categories.size() - visibleCategories);
        const int next = qBound(0, m_categoryScrollOffset + (angleDelta > 0 ? -steps : steps), maxScroll);
        if (next != m_categoryScrollOffset) {
            m_categoryScrollOffset = next;
            invalidate();
            return true;
        }
        return false;
    }

    const QList<int> filtered = filteredLauncherItems();
    const int visibleRows = qMax(1, (height() - kLauncherFooterHeight - kListTop) / kLauncherItemHeight);
    const int maximum = qMax(0, filtered.size() - visibleRows);
    const int next = qBound(0, m_scrollOffset + (angleDelta > 0 ? -steps : steps), maximum);
    if (next != m_scrollOffset) {
        m_scrollOffset = next;
        invalidate();
    }
    return true;
}

void MenuView::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    if (m_mode == Mode::Launcher)
        paintLauncher(&painter);
    else
        paintPopup(&painter);
}

void MenuView::paintPopup(QPainter *painter)
{
    const QColor base = look::panel();
    painter->setRenderHint(QPainter::Antialiasing, false);

    const QRect frame = rect();
    painter->fillRect(frame, base);
    painter->fillRect(QRect(frame.left(), frame.top(), frame.width(), 1), look::frameEdge());
    painter->fillRect(QRect(frame.left(), frame.top(), 1, frame.height()), look::frameEdge());
    painter->fillRect(QRect(frame.left(), frame.bottom(), frame.width(), 1), look::frameEdge());
    painter->fillRect(QRect(frame.right(), frame.top(), 1, frame.height()), look::frameEdge());
    painter->fillRect(QRect(frame.left() + 1, frame.top() + 1, frame.width() - 2, 1), look::menuInnerLight());
    painter->fillRect(QRect(frame.left() + 1, frame.top() + 1, 1, frame.height() - 2), look::menuInnerLight());
    painter->fillRect(QRect(frame.left() + 1, frame.bottom() - 1, frame.width() - 2, 1), look::menuInnerShadow());
    painter->fillRect(QRect(frame.right() - 1, frame.top() + 1, 1, frame.height() - 2), look::menuInnerShadow());

    bool hasLeadingItems = false;
    for (const MenuItem &item : std::as_const(m_items))
        hasLeadingItems |= item.checked || !item.icon.isNull();

    for (int index = 0; index < m_items.size(); ++index) {
        const MenuItem &item = m_items.at(index);
        const QRect itemArea = itemRect(index);
        if (item.separator) {
            const int y = itemArea.center().y();
            painter->fillRect(QRect(itemArea.left() + 4, y, itemArea.width() - 8, 1), look::menuInnerShadow());
            painter->fillRect(QRect(itemArea.left() + 4, y + 1, itemArea.width() - 8, 1), look::menuInnerLight());
            continue;
        }

        if (index == m_highlight) {
            look::paintVerticalGradient(painter, itemArea.adjusted(0, 0, 0, -1), look::selectionTop(),
                                        look::selectionBottom());
            painter->fillRect(QRect(itemArea.left(), itemArea.bottom(), itemArea.width(), 1), look::selectionEdge());
        }

        painter->setPen(item.enabled ? look::text() : palette().color(QPalette::Disabled, QPalette::Text));
        const int indent = item.depth * 12;
        if (item.checked) {
            painter->drawText(itemArea.adjusted(4 + indent, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft,
                              QStringLiteral("✓"));
        } else if (!item.icon.isNull()) {
            const QRect iconArea(itemArea.left() + 4 + indent, itemArea.center().y() - kPopupIconSize / 2,
                                 kPopupIconSize, kPopupIconSize);
            item.icon.paint(painter, iconArea, Qt::AlignCenter, item.enabled ? QIcon::Normal : QIcon::Disabled);
        }
        const int leadingWidth = hasLeadingItems ? kLeadingSlotWidth : 0;
        painter->drawText(itemArea.adjusted(kTextMargin + leadingWidth + indent, 0, -kRightMargin, 0),
                          Qt::AlignVCenter | Qt::AlignLeft, item.label);
    }
}

void MenuView::paintLauncher(QPainter *painter)
{
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->fillRect(rect(), kLauncherBackground);
    painter->fillRect(QRect(0, 0, width(), kLauncherHeaderHeight), kLauncherHeader);
    painter->fillRect(QRect(0, kLauncherHeaderHeight, kSidebarWidth, height() - kLauncherHeaderHeight),
                      kLauncherSidebar);
    painter->fillRect(QRect(0, height() - kLauncherFooterHeight, width(), kLauncherFooterHeight), kLauncherFooter);
    painter->fillRect(QRect(kSidebarWidth, kLauncherHeaderHeight, 1,
                            height() - kLauncherHeaderHeight - kLauncherFooterHeight),
                      kLauncherDivider);
    painter->fillRect(QRect(0, kLauncherHeaderHeight - 1, width(), 1), kLauncherDivider);
    painter->fillRect(QRect(0, height() - kLauncherFooterHeight, width(), 1), kLauncherDivider);

    painter->setRenderHint(QPainter::Antialiasing, true);
    const QRect avatar(16, 13, 34, 34);
    painter->setPen(Qt::NoPen);
    painter->setBrush(kLauncherAccent);
    painter->drawEllipse(avatar);
    QFont avatarFont = font();
    avatarFont.setBold(true);
    avatarFont.setPointSize(avatarFont.pointSize() + 2);
    painter->setFont(avatarFont);
    painter->setPen(Qt::white);
    painter->drawText(avatar, Qt::AlignCenter, displayUserName().left(1).toUpper());

    QFont userFont = font();
    userFont.setPointSize(userFont.pointSize() + 1);
    painter->setFont(userFont);
    painter->setPen(kLauncherText);
    painter->drawText(QRect(60, 12, kSidebarWidth - 68, 36), Qt::AlignLeft | Qt::AlignVCenter, displayUserName());

    const QRect search(kSidebarWidth + 16, 13, width() - kSidebarWidth - 32, 34);
    painter->setPen(QPen(kLauncherAccent, 1));
    painter->setBrush(Qt::white);
    painter->drawRoundedRect(search, 6, 6);
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(kLauncherSecondaryText, 1));
    painter->drawEllipse(QRect(search.left() + 12, search.top() + 9, 11, 11));
    painter->drawLine(search.left() + 21, search.top() + 19, search.left() + 26, search.top() + 24);
    painter->setFont(font());
    painter->setPen(m_query.isEmpty() ? kLauncherSecondaryText : kLauncherText);
    painter->drawText(search.adjusted(34, 0, -10, 0), Qt::AlignLeft | Qt::AlignVCenter,
                      m_query.isEmpty() ? tr("Search applications…") : m_query);

    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->save();
    painter->setClipRect(QRect(0, kCategoryTop, kSidebarWidth, height() - kLauncherFooterHeight - kCategoryTop));
    for (int index = 0; index < m_categories.size(); ++index) {
        const QRect row = categoryRect(index);
        if (row.bottom() < kCategoryTop || row.top() >= height() - kLauncherFooterHeight)
            continue;
        if (index == m_selectedCategory)
            painter->fillRect(row.adjusted(7, 0, -7, 0), kLauncherSelection);
        else if (index == m_hoverCategory)
            painter->fillRect(row.adjusted(7, 0, -7, 0), kLauncherHover);

        const QRect iconArea(row.left() + 16, row.center().y() - 10, 20, 20);
        if (!m_categories.at(index).icon.isNull()) {
            m_categories.at(index).icon.paint(painter, iconArea);
        } else {
            const QColor categoryColor = QColor::fromHsv((205 + index * 37) % 360, 165, 185);
            painter->setPen(QPen(categoryColor, 2));
            painter->setBrush(Qt::NoBrush);
            if (index == 0) {
                for (int y : { iconArea.top() + 2, iconArea.top() + 11 }) {
                    for (int x : { iconArea.left() + 2, iconArea.left() + 11 })
                        painter->drawRect(QRect(x, y, 6, 6));
                }
            } else {
                painter->drawRoundedRect(iconArea.adjusted(2, 2, -2, -2), 3, 3);
                QFont categoryFont = font();
                categoryFont.setBold(true);
                categoryFont.setPointSize(qMax(7, categoryFont.pointSize() - 2));
                painter->setFont(categoryFont);
                painter->drawText(iconArea, Qt::AlignCenter, m_categories.at(index).label.left(1).toUpper());
                painter->setFont(font());
            }
        }
        painter->setPen(kLauncherText);
        painter->drawText(row.adjusted(48, 0, -8, 0), Qt::AlignLeft | Qt::AlignVCenter,
                          m_categories.at(index).label);
    }
    painter->restore();

    const QList<int> filtered = filteredLauncherItems();
    const int visibleRows = qMax(1, (height() - kLauncherFooterHeight - kListTop) / kLauncherItemHeight);
    painter->save();
    painter->setClipRect(QRect(kSidebarWidth + 1, kListTop, width() - kSidebarWidth - 2,
                               height() - kLauncherFooterHeight - kListTop));
    for (int rowIndex = 0; rowIndex < visibleRows && m_scrollOffset + rowIndex < filtered.size(); ++rowIndex) {
        const int itemIndex = filtered.at(m_scrollOffset + rowIndex);
        const MenuItem &item = m_items.at(itemIndex);
        const QRect row = launcherItemRect(rowIndex);
        if (itemIndex == m_hoverLauncherItem || itemIndex == m_highlight)
            painter->fillRect(row.adjusted(5, 2, -10, -2),
                              itemIndex == m_hoverLauncherItem ? kLauncherHover : kLauncherSelection);

        const QRect iconArea(row.left() + 14, row.center().y() - kLauncherIconSize / 2, kLauncherIconSize,
                             kLauncherIconSize);
        if (!item.icon.isNull())
            item.icon.paint(painter, iconArea);

        const int textLeft = iconArea.right() + 12;
        QFont titleFont = font();
        titleFont.setPointSize(titleFont.pointSize() + 1);
        painter->setFont(titleFont);
        painter->setPen(kLauncherText);
        const QRect titleArea(textLeft, row.top() + 5, row.right() - textLeft - 14, 22);
        painter->drawText(titleArea, Qt::AlignLeft | Qt::AlignVCenter,
                          QFontMetrics(titleFont).elidedText(item.label, Qt::ElideRight, titleArea.width()));

        if (!item.description.isEmpty()) {
            QFont detailFont = font();
            detailFont.setPointSize(qMax(7, detailFont.pointSize() - 1));
            painter->setFont(detailFont);
            painter->setPen(kLauncherSecondaryText);
            const QRect detailArea(textLeft, row.top() + 27, row.right() - textLeft - 14, 18);
            painter->drawText(detailArea, Qt::AlignLeft | Qt::AlignVCenter,
                              QFontMetrics(detailFont).elidedText(item.description, Qt::ElideRight,
                                                                  detailArea.width()));
        }
    }
    painter->restore();

    if (filtered.isEmpty()) {
        painter->setFont(font());
        painter->setPen(kLauncherSecondaryText);
        painter->drawText(QRect(kSidebarWidth + 20, kListTop + 20, width() - kSidebarWidth - 40, 40),
                          Qt::AlignCenter, tr("No applications match your search"));
    } else if (filtered.size() > visibleRows) {
        const QRect track(width() - 7, kListTop + 4, 3,
                          height() - kLauncherFooterHeight - kListTop - 8);
        painter->fillRect(track, kLauncherDivider);
        const int thumbHeight = qMax(24, track.height() * visibleRows / filtered.size());
        const int maximum = filtered.size() - visibleRows;
        const int thumbY = track.top() + (track.height() - thumbHeight) * m_scrollOffset / maximum;
        painter->fillRect(QRect(track.left(), thumbY, track.width(), thumbHeight), kLauncherAccent);
    }

    painter->setFont(font());
    painter->setPen(kLauncherText);
    const QRect applicationsTab(14, height() - kLauncherFooterHeight, 145, kLauncherFooterHeight);
    for (int y = applicationsTab.center().y() - 7; y <= applicationsTab.center().y() + 5; y += 8) {
        for (int x = applicationsTab.left() + 2; x <= applicationsTab.left() + 10; x += 8) {
            painter->setPen(QPen(kLauncherAccent, 1));
            painter->drawRect(QRect(x, y, 6, 6));
        }
    }
    painter->setPen(kLauncherText);
    painter->drawText(applicationsTab.adjusted(28, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter,
                      tr("Applications"));
    painter->fillRect(QRect(applicationsTab.left(), height() - 3, applicationsTab.width(), 3), kLauncherAccent);

    const QRect quit(width() - 128, height() - kLauncherFooterHeight, 116, kLauncherFooterHeight);
    painter->setPen(QPen(kLauncherAccent, 2));
    painter->setBrush(Qt::NoBrush);
    painter->drawEllipse(QRect(quit.left() + 8, quit.center().y() - 9, 18, 18));
    painter->drawLine(quit.left() + 17, quit.center().y() - 12, quit.left() + 17, quit.center().y() - 2);
    painter->setPen(kLauncherText);
    painter->drawText(quit.adjusted(34, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, tr("Quit B.QS"));

    painter->setPen(QPen(kLauncherBorder, 1));
    painter->setBrush(Qt::NoBrush);
    painter->drawRect(rect().adjusted(0, 0, -1, -1));
}

void MenuView::mouseMoveEvent(QMouseEvent *event)
{
    if (m_mode == Mode::Launcher) {
        setLauncherHover(categoryAt(event->position().toPoint()), launcherItemAt(event->position().toPoint()));
        return;
    }
    setHighlight(itemAt(event->position().toPoint()));
}

void MenuView::mousePressEvent(QMouseEvent *event)
{
    if (m_mode == Mode::Launcher) {
        setLauncherHover(categoryAt(event->position().toPoint()), launcherItemAt(event->position().toPoint()));
        return;
    }
    setHighlight(itemAt(event->position().toPoint()));
}

void MenuView::mouseReleaseEvent(QMouseEvent *event)
{
    const QPoint position = event->position().toPoint();
    if (m_mode == Mode::Launcher) {
        const QRect quit(width() - 128, height() - kLauncherFooterHeight, 116, kLauncherFooterHeight);
        if (quit.contains(position)) {
            emit triggered(-2);
            return;
        }
        const int category = categoryAt(position);
        if (category >= 0) {
            m_selectedCategory = category;
            m_query.clear();
            m_scrollOffset = 0;
            const QList<int> filtered = filteredLauncherItems();
            m_highlight = filtered.isEmpty() ? -1 : filtered.first();
            invalidate();
            return;
        }
        const int item = launcherItemAt(position);
        if (item >= 0)
            emit triggered(m_items.at(item).id);
        return;
    }

    const int index = itemAt(position);
    if (index < 0) {
        emit dismissed();
        return;
    }
    if (m_items.at(index).enabled)
        emit triggered(m_items.at(index).id);
}

void MenuView::leaveEvent(QEvent *event)
{
    Q_UNUSED(event);
    if (m_mode == Mode::Launcher) {
        setLauncherHover(-1, -1);
        return;
    }
    setHighlight(-1);
}

QRect MenuView::itemRect(int index) const
{
    int y = kFrameWidth;
    for (int i = 0; i < m_items.size(); ++i) {
        const int height = m_items.at(i).separator ? kSeparatorHeight : m_itemHeight;
        if (i == index)
            return QRect(kFrameWidth, y, width() - 2 * kFrameWidth, height);
        y += height;
    }
    return {};
}

int MenuView::itemAt(const QPoint &position) const
{
    for (int index = 0; index < m_items.size(); ++index) {
        if (m_items.at(index).separator || !m_items.at(index).enabled)
            continue;
        if (itemRect(index).contains(position))
            return index;
    }
    return -1;
}

QRect MenuView::categoryRect(int index) const
{
    return QRect(0, kCategoryTop + (index - m_categoryScrollOffset) * kCategoryHeight, kSidebarWidth, kCategoryHeight);
}

int MenuView::categoryAt(const QPoint &position) const
{
    if (position.x() <= 0 || position.x() >= kSidebarWidth || position.y() < kCategoryTop
        || position.y() >= height() - kLauncherFooterHeight) {
        return -1;
    }
    const int row = (position.y() - kCategoryTop) / kCategoryHeight;
    const int index = m_categoryScrollOffset + row;
    return index >= 0 && index < m_categories.size() ? index : -1;
}

QRect MenuView::launcherItemRect(int visibleRow) const
{
    return QRect(kSidebarWidth + 1, kListTop + visibleRow * kLauncherItemHeight, width() - kSidebarWidth - 1,
                 kLauncherItemHeight);
}

int MenuView::launcherItemAt(const QPoint &position) const
{
    if (position.x() <= kSidebarWidth || position.y() < kListTop
        || position.y() >= height() - kLauncherFooterHeight) {
        return -1;
    }
    const int row = (position.y() - kListTop) / kLauncherItemHeight;
    const int positionInList = m_scrollOffset + row;
    const QList<int> filtered = filteredLauncherItems();
    return positionInList >= 0 && positionInList < filtered.size() ? filtered.at(positionInList) : -1;
}

QList<int> MenuView::filteredLauncherItems() const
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

void MenuView::rebuildCategories()
{
    m_categories.clear();
    m_categoryScrollOffset = 0;
    m_categories.append(
            { QStringLiteral("*"), tr("All applications"), applicationIcon(QStringLiteral("view-app-grid")), {} });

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
                                  applicationIcon(QStringLiteral("applications-other")), otherIds });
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
                              applicationIcon(QStringLiteral("applications-other")), otherIds });
    }
}

void MenuView::ensureLauncherHighlightVisible()
{
    const QList<int> filtered = filteredLauncherItems();
    if (filtered.isEmpty()) {
        m_highlight = -1;
        m_scrollOffset = 0;
        return;
    }
    int position = filtered.indexOf(m_highlight);
    if (position < 0) {
        position = 0;
        m_highlight = filtered.first();
    }
    const int visibleRows = qMax(1, (height() - kLauncherFooterHeight - kListTop) / kLauncherItemHeight);
    if (position < m_scrollOffset)
        m_scrollOffset = position;
    else if (position >= m_scrollOffset + visibleRows)
        m_scrollOffset = position - visibleRows + 1;
    m_scrollOffset = qBound(0, m_scrollOffset, qMax(0, filtered.size() - visibleRows));
}

void MenuView::setLauncherHover(int category, int item)
{
    if (m_hoverCategory == category && m_hoverLauncherItem == item)
        return;
    m_hoverCategory = category;
    m_hoverLauncherItem = item;
    if (item >= 0)
        m_highlight = item;
    invalidate();
}

void MenuView::setHighlight(int index)
{
    if (m_highlight == index)
        return;
    m_highlight = index;
    invalidate();
}

int MenuView::nextSelectable(int from, int direction) const
{
    if (m_items.isEmpty())
        return -1;

    int index = from;
    for (int step = 0; step < m_items.size(); ++step) {
        index += direction;
        if (index < 0)
            index = m_items.size() - 1;
        else if (index >= m_items.size())
            index = 0;
        if (!m_items.at(index).separator && m_items.at(index).enabled)
            return index;
    }
    return -1;
}

} // namespace bqs::shell
