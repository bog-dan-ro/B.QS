#pragma once

#include <QLayout>
#include <QList>

namespace bqs::shell {

class TrayLayout final : public QLayout
{
    Q_OBJECT

public:
    enum class Anchor { TopLeft, Flow, TopRight };

    explicit TrayLayout(QWidget *parent = nullptr);
    ~TrayLayout() override;

    void addWidget(QWidget *widget, Anchor anchor = Anchor::Flow, int index = -1);

    // QLayoutItem interface
    QSize sizeHint() const override;
    QSize minimumSize() const override;
    Qt::Orientations expandingDirections() const override;
    void setGeometry(const QRect &rect) override;
    bool hasHeightForWidth() const override;
    int heightForWidth(int width) const override;
    int minimumHeightForWidth(int width) const override;

    // QLayout interface
    void addItem(QLayoutItem *item) override;
    QLayoutItem *itemAt(int index) const override;
    QLayoutItem *takeAt(int index) override;
    int count() const override;
    int indexOf(const QWidget *widget) const override;
    int indexOf(const QLayoutItem *item) const override;

private:
    void sortItems();
    int doLayout(const QRect &rect, bool testOnly) const;

private:
    struct LayoutItem
    {
        QLayoutItem *item = nullptr;
        Anchor anchor = Anchor::Flow;
        int index = 0;
    };
    QList<LayoutItem> m_items;
    int m_globalIndex = 1000;
};

} // namespace bqs::shell
