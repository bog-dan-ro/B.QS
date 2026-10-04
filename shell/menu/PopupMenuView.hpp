#pragma once

#include "shell/MenuView.hpp"

#include <QFrame>
#include <QList>

class QListView;
class QStandardItemModel;
class QKeyEvent;

namespace bqs::shell {

class PopupMenuView : public QFrame
{
    Q_OBJECT

public:
    explicit PopupMenuView(QWidget *parent = nullptr);

    void setItems(const QList<MenuItem> &items);
    QSize preferredSize() const;
    void clearHighlight();
    int nextSelectable(int from, int direction) const;
    bool handleKey(QKeyEvent *event);
    bool scroll(int angleDelta, const QPoint &pos);
    void handleMouseMove(const QPoint &pos);
    void handleMouseRelease(const QPoint &pos);

Q_SIGNALS:
    void triggered(int id);
    void dismissed();
    void needsUpdate();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    void onPopupItemClicked(const QModelIndex &index);

    QListView *m_listView = nullptr;
    QStandardItemModel *m_model = nullptr;
    QList<MenuItem> m_items;
    bool m_keyboardNavigation = false;
};

} // namespace bqs::shell
