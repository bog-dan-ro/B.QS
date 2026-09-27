#pragma once

#include <QFontMetrics>
#include <QStyledItemDelegate>

namespace bqs::shell {

constexpr int kPopupFrameWidth = 2;
constexpr int kPopupLeftMargin = 10;
constexpr int kPopupLeadingSlotWidth = 20;
constexpr int kPopupRightMargin = 16;
constexpr int kPopupSeparatorHeight = 7;
constexpr int kPopupIconSize = 16;

inline int popupItemHeight(const QFontMetrics &fm)
{
    return qMax(22, fm.height() + 6);
}

class PopupItemDelegate final : public QStyledItemDelegate
{
    Q_OBJECT

public:
    explicit PopupItemDelegate(QObject *parent = nullptr);

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
};

class CategoryItemDelegate final : public QStyledItemDelegate
{
    Q_OBJECT

public:
    explicit CategoryItemDelegate(QObject *parent = nullptr);

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
};

class AppItemDelegate final : public QStyledItemDelegate
{
    Q_OBJECT

public:
    explicit AppItemDelegate(QObject *parent = nullptr);

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
};

} // namespace bqs::shell
