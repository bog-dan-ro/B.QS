#pragma once

#include "shell/MenuView.hpp"
#include "shell/applications/DesktopMenu.hpp"

#include <QFrame>
#include <QList>
#include <QSet>
#include <QSize>
#include <QString>

class QLabel;
class QLineEdit;
class QListView;
class QPushButton;
class QStandardItemModel;
class QKeyEvent;

namespace bqs::shell {

class LauncherView : public QFrame
{
    Q_OBJECT

public:
    struct Category
    {
        QString key;
        QString label;
        QIcon icon;
        QSet<QString> appIds;
    };

    explicit LauncherView(QWidget *parent = nullptr);

    void setItems(const QList<MenuItem> &items);
    void setMenuCategories(const QList<DesktopMenuCategory> &categories);
    QSize preferredSize() const;
    QSize sizeHint() const override;
    void clearHighlight();
    //! Forget the search, so that the next time the launcher opens it lists everything.
    void resetSearch();
    bool handleKey(QKeyEvent *event);
    bool scroll(int angleDelta, const QPoint &localPos = QPoint());
    void handleMouseMove(const QPoint &pos);
    void handleMouseRelease(const QPoint &pos);

Q_SIGNALS:
    void triggered(int id);
    void dismissed();
    void needsUpdate();
    //! Right-click, or Menu / Shift+F10, on item \a id; \a position is in this view.
    void contextMenuRequested(int id, const QPoint &position);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    void updateFilteredItems();
    void rebuildCategories();
    QList<int> filteredLauncherItems() const;
    void onAppActivated(const QModelIndex &index);

    QLabel *m_avatarLabel = nullptr;
    QLabel *m_userLabel = nullptr;
    QLineEdit *m_searchEdit = nullptr;

    QListView *m_categoryView = nullptr;
    QStandardItemModel *m_categoryModel = nullptr;

    QListView *m_appView = nullptr;
    QStandardItemModel *m_appModel = nullptr;

    QLabel *m_appTabLabel = nullptr;
    QPushButton *m_quitButton = nullptr;

    QList<MenuItem> m_items;
    QList<DesktopMenuCategory> m_menuCategories;
    QList<Category> m_categories;
    int m_selectedCategory = 0;
    QString m_query;
};

} // namespace bqs::shell
