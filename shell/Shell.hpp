#pragma once

#include <QColor>
#include <QEvent>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QRegion>

class QKeyEvent;

namespace bqs {

namespace wm {
class Window;
class WindowManager;
}

namespace shell {

class Deskbar;
class MenuView;
class Session;
class ShellWidget;

/*!
 * The BeOS-like desktop shell, running inside the compositor process.
 *
 * The shell owns the desktop backdrop, the Deskbar and the menus. Its widgets
 * are composited as ordinary layers above the window stack rather than being
 * Wayland clients of B.QS, so the shell has direct access to window-manager
 * state with no IPC. The interface to the rest of the compositor is deliberately
 * narrow - a layer list, pointer and key routing, and the area windows may use -
 * so that the shell can move into its own process later.
 */
class Shell final : public QObject
{
    Q_OBJECT

public:
    struct Layer
    {
        ShellWidget *widget = nullptr;
        QRect geometry;
        //! Shell layers fill every pixel of their rectangle, so they occlude.
        bool opaque = true;
    };

    Shell(wm::WindowManager *windowManager, const QString &waylandSocket, QObject *parent = nullptr);

    void setOutputSize(const QSize &size);
    QColor desktopColor() const;
    //! Pass the XWayland display on to the applications the shell launches.
    void setX11Display(const QString &display);

    //! Bottom to top; only the layers that are currently on screen.
    QList<Layer> layers() const;
    //! The output region the shell has dirtied, cleared as it is read.
    QRegion takeDamage();

    bool handlePointerPress(const QPoint &position, Qt::MouseButton button);
    bool handlePointerMove(const QPoint &position);
    bool handlePointerRelease(const QPoint &position, Qt::MouseButton button);
    //! A press that reached the desktop, i.e. no shell layer and no window.
    bool handleDesktopPress(const QPoint &position, Qt::MouseButton button);
    bool handleKeyPress(QKeyEvent *event);

    bool isPointerGrabbed() const;
    //! True when a shell layer is under \a position, so the pointer is ours.
    bool coversPoint(const QPoint &position) const;

Q_SIGNALS:
    void damaged();
    void quitRequested();

private:
    //! Which corner of the menu the anchor point pins.
    enum class MenuCorner { TopLeft, TopRight };

    void relayout();
    void addDamage(const QRegion &region);
    void syncWindowList();
    void openMenu(const QPoint &anchor, MenuCorner corner);
    void closeMenu();
    void activateMenuItem(int id);
    ShellWidget *layerAt(const QPoint &position, QPoint *layerLocal) const;
    void deliverMouse(QWidget *target, QEvent::Type type, const QPoint &local, const QPoint &global,
                      Qt::MouseButton button, Qt::MouseButtons buttons);
    void setHoverLayer(ShellWidget *layer);

    wm::WindowManager *m_windowManager = nullptr;
    Session *m_session = nullptr;
    Deskbar *m_deskbar = nullptr;
    MenuView *m_menu = nullptr;

    QSize m_outputSize;
    QRect m_deskbarGeometry;
    QRect m_menuGeometry;
    QPoint m_menuAnchor;
    MenuCorner m_menuCorner = MenuCorner::TopLeft;
    bool m_menuVisible = false;
    bool m_desktopMenuPending = false;

    QRegion m_damage;
    QPointer<QWidget> m_pointerTarget;
    ShellWidget *m_pointerLayer = nullptr;
    ShellWidget *m_hoverLayer = nullptr;
};

} // namespace shell
} // namespace bqs
