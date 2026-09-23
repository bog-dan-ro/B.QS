#include "shell/menu/LauncherDelegates.hpp"

#include "decorations/BeLook.hpp"

#include <QFontMetrics>
#include <QIcon>
#include <QPainter>

namespace bqs::shell {
namespace {

constexpr int kTextMargin = 14;
constexpr int kRightMargin = 20;
constexpr int kSeparatorHeight = 7;
constexpr int kPopupIconSize = 16;
constexpr int kLeadingSlotWidth = 22;

constexpr int kSidebarWidth = 190;
constexpr int kCategoryHeight = 30;
constexpr int kLauncherItemHeight = 52;
constexpr int kLauncherIconSize = 34;

const QColor kLauncherSelection{ 220, 231, 244 };
const QColor kLauncherHover{ 232, 238, 246 };
const QColor kLauncherText{ 28, 31, 36 };
const QColor kLauncherSecondaryText{ 91, 96, 105 };

} // namespace

PopupItemDelegate::PopupItemDelegate(QObject *parent) : QStyledItemDelegate(parent)
{
}

void PopupItemDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const bool isSeparator = index.data(Qt::UserRole + 2).toBool();
    if (isSeparator) {
        const int y = option.rect.center().y();
        painter->fillRect(QRect(option.rect.left() + 4, y, option.rect.width() - 8, 1), look::menuInnerShadow());
        painter->fillRect(QRect(option.rect.left() + 4, y + 1, option.rect.width() - 8, 1), look::menuInnerLight());
        return;
    }

    const bool isSelected = (option.state & QStyle::State_Selected) || (option.state & QStyle::State_MouseOver);
    if (isSelected) {
        look::paintVerticalGradient(painter, option.rect.adjusted(0, 0, 0, -1), look::selectionTop(), look::selectionBottom());
        painter->fillRect(QRect(option.rect.left(), option.rect.bottom(), option.rect.width(), 1), look::selectionEdge());
    }

    const bool enabled = (index.flags() & Qt::ItemIsEnabled) != 0;
    painter->setPen(enabled ? look::text() : option.palette.color(QPalette::Disabled, QPalette::Text));

    const int depth = index.data(Qt::UserRole + 3).toInt();
    const int indent = depth * 12;
    const bool checked = index.data(Qt::UserRole + 1).toBool();
    const QIcon icon = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));

    if (checked) {
        painter->drawText(option.rect.adjusted(4 + indent, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("✓"));
    } else if (!icon.isNull()) {
        const QRect iconArea(option.rect.left() + 4 + indent, option.rect.center().y() - kPopupIconSize / 2,
                             kPopupIconSize, kPopupIconSize);
        icon.paint(painter, iconArea, Qt::AlignCenter, enabled ? QIcon::Normal : QIcon::Disabled);
    }

    const bool hasLeading = checked || !icon.isNull();
    const int leadingWidth = hasLeading ? kLeadingSlotWidth : 0;
    painter->drawText(option.rect.adjusted(kTextMargin + leadingWidth + indent, 0, -kRightMargin, 0),
                      Qt::AlignVCenter | Qt::AlignLeft, index.data(Qt::DisplayRole).toString());
}

QSize PopupItemDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    if (index.data(Qt::UserRole + 2).toBool())
        return QSize(option.rect.width(), kSeparatorHeight);
    return QSize(option.rect.width(), qMax(20, option.fontMetrics.height() + 6));
}

CategoryItemDelegate::CategoryItemDelegate(QObject *parent) : QStyledItemDelegate(parent)
{
}

void CategoryItemDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const bool isSelected = (option.state & QStyle::State_Selected) != 0;
    const bool isHovered = (option.state & QStyle::State_MouseOver) != 0;

    if (isSelected)
        painter->fillRect(option.rect.adjusted(7, 0, -7, 0), kLauncherSelection);
    else if (isHovered)
        painter->fillRect(option.rect.adjusted(7, 0, -7, 0), kLauncherHover);

    const QRect iconArea(option.rect.left() + 16, option.rect.center().y() - 10, 20, 20);
    const QIcon icon = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
    if (!icon.isNull()) {
        icon.paint(painter, iconArea);
    } else {
        const int row = index.row();
        const QColor categoryColor = QColor::fromHsv((205 + row * 37) % 360, 165, 185);
        painter->setPen(QPen(categoryColor, 2));
        painter->setBrush(Qt::NoBrush);
        if (row == 0) {
            for (int y : { iconArea.top() + 2, iconArea.top() + 11 }) {
                for (int x : { iconArea.left() + 2, iconArea.left() + 11 })
                    painter->drawRect(QRect(x, y, 6, 6));
            }
        } else {
            painter->drawRoundedRect(iconArea.adjusted(2, 2, -2, -2), 3, 3);
            QFont categoryFont = option.font;
            categoryFont.setBold(true);
            categoryFont.setPointSize(qMax(7, categoryFont.pointSize() - 2));
            painter->setFont(categoryFont);
            const QString label = index.data(Qt::DisplayRole).toString();
            painter->drawText(iconArea, Qt::AlignCenter, label.left(1).toUpper());
        }
    }

    painter->setFont(option.font);
    painter->setPen(kLauncherText);
    painter->drawText(option.rect.adjusted(48, 0, -8, 0), Qt::AlignLeft | Qt::AlignVCenter,
                      index.data(Qt::DisplayRole).toString());
}

QSize CategoryItemDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    Q_UNUSED(option);
    Q_UNUSED(index);
    return QSize(kSidebarWidth, kCategoryHeight);
}

AppItemDelegate::AppItemDelegate(QObject *parent) : QStyledItemDelegate(parent)
{
}

void AppItemDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const int id = index.data(Qt::UserRole).toInt();
    if (id == -1) {
        painter->setFont(option.font);
        painter->setPen(kLauncherSecondaryText);
        painter->drawText(option.rect.adjusted(20, 15, -20, 0), Qt::AlignLeft | Qt::AlignTop,
                          index.data(Qt::DisplayRole).toString());
        return;
    }

    const bool isSelected = (option.state & QStyle::State_Selected) != 0;
    const bool isHovered = (option.state & QStyle::State_MouseOver) != 0;

    if (isSelected || isHovered) {
        painter->fillRect(option.rect.adjusted(5, 2, -10, -2),
                          isSelected ? kLauncherSelection : kLauncherHover);
    }

    const QRect iconArea(option.rect.left() + 14, option.rect.center().y() - kLauncherIconSize / 2,
                         kLauncherIconSize, kLauncherIconSize);
    const QIcon icon = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
    if (!icon.isNull())
        icon.paint(painter, iconArea);

    const int textLeft = iconArea.right() + 12;
    QFont titleFont = option.font;
    titleFont.setPointSize(titleFont.pointSize() + 1);
    titleFont.setBold(true);
    painter->setFont(titleFont);
    painter->setPen(kLauncherText);
    const QRect titleArea(textLeft, option.rect.top() + 5, option.rect.right() - textLeft - 14, 22);
    const QString title = index.data(Qt::DisplayRole).toString();
    painter->drawText(titleArea, Qt::AlignLeft | Qt::AlignVCenter,
                      QFontMetrics(titleFont).elidedText(title, Qt::ElideRight, titleArea.width()));

    const QString description = index.data(Qt::UserRole + 1).toString();
    if (!description.isEmpty()) {
        QFont detailFont = option.font;
        detailFont.setPointSize(qMax(8, detailFont.pointSize() - 1));
        painter->setFont(detailFont);
        painter->setPen(kLauncherSecondaryText);
        const QRect detailArea(textLeft, option.rect.top() + 27, option.rect.right() - textLeft - 14, 18);
        painter->drawText(detailArea, Qt::AlignLeft | Qt::AlignVCenter,
                          QFontMetrics(detailFont).elidedText(description, Qt::ElideRight, detailArea.width()));
    }
}

QSize AppItemDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    Q_UNUSED(index);
    return QSize(option.rect.width(), kLauncherItemHeight);
}

} // namespace bqs::shell
