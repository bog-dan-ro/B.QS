#pragma once

#include "shell/ShellWidget.hpp"
#include "shell/applications/DesktopMenu.hpp"

#include <QIcon>
#include <QList>
#include <QString>
#include <QStringList>

class QKeyEvent;
class QPainter;

namespace bqs::shell {

struct MenuItem
{
    QString label;
    int id = -1;
    bool separator = false;
    bool enabled = true;
    bool checked = false;
    int depth = 0;
    QIcon icon;
    QString description;
    QStringList categories;
    QStringList keywords;
    QString desktopId;

    static MenuItem action(const QString &label, int id, bool enabled = true, bool checked = false, int depth = 0,
                           const QIcon &icon = {})
    {
        return { label, id, false, enabled, checked, depth, icon, {}, {}, {}, {} };
    }
    static MenuItem divider() { return { QString(), -1, true, false, false, 0, {}, {}, {}, {}, {} }; }
    static MenuItem launcher(const QString &label, const QString &description, int id, const QStringList &categories,
                             const QStringList &keywords, const QIcon &icon = {}, const QString &desktopId = {})
    {
        return { label, id, false, true, false, 0, icon, description, categories, keywords, desktopId };
    }
};

/*!
 * A shell-owned menu, painted into the compositor rather than by QMenu.
 *
 * QMenu would become a window of the host session, which a compositor must
 * never do. The main applications menu uses a light two-pane launcher while
 * status-notifier menus retain the compact popup presentation.
 */
class MenuView final : public ShellWidget
{
    Q_OBJECT

public:
    explicit MenuView(QWidget *parent = nullptr);

    void setItems(const QList<MenuItem> &items);
    void setLauncherItems(const QList<MenuItem> &items);
    void setMenuCategories(const QList<DesktopMenuCategory> &categories);
    QSize preferredSize() const;

    void clearHighlight();
    //! Keyboard navigation: returns true when the key was used.
    bool handleKey(QKeyEvent *event);
    //! Scroll the launcher by a mouse-wheel angle delta.
    bool scroll(int angleDelta);

Q_SIGNALS:
    void triggered(int id);
    void dismissed();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    enum class Mode
    {
        Popup,
        Launcher
    };

    struct Category
    {
        QString key;
        QString label;
        QIcon icon;
        QSet<QString> appIds;
    };

    void paintPopup(QPainter *painter);
    void paintLauncher(QPainter *painter);
    QRect itemRect(int index) const;
    int itemAt(const QPoint &position) const;
    QRect categoryRect(int index) const;
    int categoryAt(const QPoint &position) const;
    QRect launcherItemRect(int visibleRow) const;
    int launcherItemAt(const QPoint &position) const;
    QList<int> filteredLauncherItems() const;
    void rebuildCategories();
    void ensureLauncherHighlightVisible();
    void setLauncherHover(int category, int item);
    void setHighlight(int index);
    int nextSelectable(int from, int direction) const;

    Mode m_mode = Mode::Popup;
    QList<MenuItem> m_items;
    QList<DesktopMenuCategory> m_menuCategories;
    QList<Category> m_categories;
    int m_highlight = -1;
    int m_selectedCategory = 0;
    int m_hoverCategory = -1;
    int m_hoverLauncherItem = -1;
    int m_scrollOffset = 0;
    int m_categoryScrollOffset = 0;
    QString m_query;
    int m_itemHeight = 20;
};

} // namespace bqs::shell
