#pragma once

#include "shell/ShellWidget.hpp"

#include <QIcon>
#include <QList>
#include <QString>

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

    static MenuItem action(const QString &label, int id, bool enabled = true, bool checked = false, int depth = 0,
                           const QIcon &icon = {})
    {
        return { label, id, false, enabled, checked, depth, icon };
    }
    static MenuItem divider() { return { QString(), -1, true, false, false, 0, {} }; }
};

/*!
 * A BeOS-style menu, painted by the shell rather than by QMenu.
 *
 * QMenu would become a window of the host session, which a compositor must
 * never do, so the shell draws its own menus into a compositor-owned layer.
 */
class MenuView final : public ShellWidget
{
    Q_OBJECT

public:
    explicit MenuView(QWidget *parent = nullptr);

    void setItems(const QList<MenuItem> &items);
    QSize preferredSize() const;

    void clearHighlight();
    //! Keyboard navigation: returns true when the key was used.
    bool handleKey(int key);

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
    QRect itemRect(int index) const;
    int itemAt(const QPoint &position) const;
    void setHighlight(int index);
    int nextSelectable(int from, int direction) const;

    QList<MenuItem> m_items;
    int m_highlight = -1;
    int m_itemHeight = 20;
};

} // namespace bqs::shell
