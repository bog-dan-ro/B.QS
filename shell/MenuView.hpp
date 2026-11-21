#pragma once

#include "shell/ShellWidget.hpp"
#include "shell/applications/DesktopMenu.hpp"

#include <QIcon>
#include <QList>
#include <QString>
#include <QStringList>

class QKeyEvent;
class QMouseEvent;
class QStackedLayout;

namespace bqs::shell {

class PopupMenuView;
class LauncherView;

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
    bool checkable = false;

    static MenuItem action(const QString &label, int id, bool enabled = true, bool checked = false, int depth = 0,
                           const QIcon &icon = {}, bool checkable = false)
    {
        return { label, id, false, enabled, checked, depth, icon, {}, {}, {}, {}, checkable || checked };
    }
    static MenuItem divider() { return { QString(), -1, true, false, false, 0, {}, {}, {}, {}, {}, false }; }
    static MenuItem launcher(const QString &label, const QString &description, int id, const QStringList &categories,
                             const QStringList &keywords, const QIcon &icon = {}, const QString &desktopId = {})
    {
        return { label, id, false, true, false, 0, icon, description, categories, keywords, desktopId, false };
    }
};

/*!
 * A shell-owned menu, painted into the compositor rather than by QMenu.
 *
 * Composes PopupMenuView for context/status menus and LauncherView for
 * the two-pane application launcher.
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
    QSize sizeHint() const override { return preferredSize(); }
    QSize minimumSizeHint() const override { return QSize(0, 0); }

    enum class Mode
    {
        Popup,
        Launcher
    };

    Mode mode() const { return m_mode; }

    void clearHighlight();
    //! The launcher starts from an empty search each time it opens.
    void resetLauncherSearch();
    //! Keyboard navigation: returns true when the key was used.
    bool handleKey(QKeyEvent *event);
    //! Scroll the launcher by a mouse-wheel angle delta.
    bool scroll(int angleDelta, const QPoint &localPos = QPoint());

Q_SIGNALS:
    void triggered(int id);
    void dismissed();
    //! The launcher asks for item \a id's menu at \a position, in this view.
    void launcherContextMenuRequested(int id, const QPoint &position);

protected:
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    Mode m_mode = Mode::Popup;
    bool m_inMouseEvent = false;
    QStackedLayout *m_stackLayout = nullptr;
    PopupMenuView *m_popupView = nullptr;
    LauncherView *m_launcherView = nullptr;
};

} // namespace bqs::shell
