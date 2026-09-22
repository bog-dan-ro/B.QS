#pragma once

#include <QLayout>
#include <QObject>

namespace bqs::shell {

class TrayLayout final : protected QLayout
{
    Q_OBJECT
public:
    enum class Anchor { TopLeft, Flow, TopRight };

public:
    TrayLayout(QWidget *parent = nullptr);
    ~TrayLayout();

    void addWidget(QWidget *widget, Anchor anchor = Anchor::Flow, int index = -1);

protected:
    // QLayoutItem interface
    QSize sizeHint() const final;
    QSize minimumSize() const final;
    Qt::Orientations expandingDirections() const final;
    void setGeometry(const QRect &rect) final;
    bool hasHeightForWidth() const final;
    int heightForWidth(int width) const final;
    int minimumHeightForWidth(int width) const final;

    // QLayout interface
    void addItem(QLayoutItem *item) final;
    QLayoutItem *itemAt(int index) const final;
    QLayoutItem *takeAt(int index) final;
    int count() const final;

private:
    void sortItems();
    int doLayout(const QRect &rect, bool testOnly) const;

private:
    struct LayoutItem
    {
        QLayoutItem *item;
        Anchor anchor;
        int index;
    };
    QList<LayoutItem> m_items;
};
} // namespace bqs::shell
