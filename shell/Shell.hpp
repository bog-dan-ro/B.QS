#pragma once

#include <functional>
#include <QColor>
#include <QElapsedTimer>
#include <QEvent>
#include <QHash>
#include <QIcon>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QRegion>
#include <QStringList>

class QKeyEvent;

namespace bsecret::session {
class Channel;
}

namespace bqs {

namespace platform { class DisplayManager; }

namespace wm {
class Window;
class WindowManager;
} // namespace wm

namespace shell {

struct ApplicationEntry;
class AudioManagerView;
class Desktop;
class DesktopService;
class DisplayService;
class DesktopView;
class Deskbar;
class DBusMenuModel;
struct MenuItem;
class MenuView;
class NotificationManagerView;
class SecretMarkApplet;
class SecretPromptView;
class Session;
class HelperSupervisor;
class ShellWidget;
class StatusNotifierItemProxy;
class StatusNotifierManager;
class ToolTipView;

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
        bool acceptsInput = true;
    };

    Shell(wm::WindowManager *windowManager, const QString &waylandSocket, QObject *parent = nullptr);
    ~Shell() override;

    void setOutputSize(const QSize &size);
    void setOutputGeometry(const QRect &geometry);
    void setDisplayManager(platform::DisplayManager *manager);
    /*!
     * Start the Displays preferences, or bring its window forward when it is
     * already running. Displays is a client of its own; see SettingsService.
     */
    void openDisplaySettings();
    bool handleKeyRelease(QKeyEvent *event);
    QColor desktopColor() const;
    DesktopView *desktopView(const QRect &output);
    //! Start the Desktop preferences, or bring its window forward.
    void openDesktopSettings();
    /*!
     * Start what a desktop session needs: the icon theme for Qt clients (Session::setUpClientTheme)
     * and the polkit authentication agent, if bqs-polkit-agent is installed, kept running. Not done
     * by the constructor: tests build shells and must not start session services.
     * BQS_NO_POLKIT_AGENT skips the agent.
     */
    void startSessionServices();
    //! False while a B.Secret prompt is up: no screenshot may keep a recovery key or a prompt.
    bool allowsScreenshot() const { return !m_secretPromptVisible; }
    /*!
     * While the compositor takes a screenshot the session's B.Secret mark is not drawn: a screenshot is a
     * file any program of the user can read, and the mark must stay unknown to them. Takes effect on the
     * next frame (the Deskbar is redrawn whole). No-op without B.Secret.
     */
    void setSecretMarkHidden(bool hidden);
#ifdef BQS_HAVE_BSECRET
    /*!
     * Draw and answer the prompts of B.Secret's core on \a channel (taken over). startSessionServices()
     * does this with the installed bsecret-core; tests attach a channel of their own.
     */
    void attachSecretChannel(bsecret::session::Channel *channel);
    SecretPromptView *secretPrompt() const { return m_secretPromptVisible ? m_secretPrompt : nullptr; }
    SecretMarkApplet *secretMarkApplet() const { return m_secretMark; }
#endif
    //! Pass the XWayland display on to the applications the shell launches.
    void setX11Display(const QString &display);

    /*!
     * The applications pinned to the Deskbar, in its order: desktop file ids,
     * or a preference application's executable name. A pinned application
     * keeps its row while it is not running, and a click starts it.
     */
    QStringList pinnedApplications() const { return m_pinned; }
    //! Pin \a id to the Deskbar or unpin it, and save the pins at once.
    void setPinned(const QString &id, bool pinned);

    //! Bottom to top; only the layers that are currently on screen.
    QList<Layer> layers() const;
    //! The output region the shell has dirtied, cleared as it is read.
    QRegion takeDamage();

    Deskbar *deskbar() const { return m_deskbar; }
    AudioManagerView *audioManager() const { return m_audioManager; }
    NotificationManagerView *notificationManager() const { return m_notificationManager; }

    void openAudioManager(const QPoint &anchor);
    void closeAudioManager();
    void toggleAudioManager(const QPoint &anchor);
    void openNotificationManager(const QPoint &anchor);
    void closeNotificationManager();
    void toggleNotificationManager(const QPoint &anchor);

    bool handlePointerPress(const QPoint &position, Qt::MouseButton button);
    bool handlePointerMove(const QPoint &position);
    bool handlePointerRelease(const QPoint &position, Qt::MouseButton button);
    bool handleMouseWheel(const QPoint &angleDelta);
    //! A press that reached the desktop, i.e. no shell layer and no window.
    bool handleDesktopPress(const QPoint &position, Qt::MouseButton button);
    bool handleKeyPress(QKeyEvent *event);
    void cycleWindows(bool reverse);

    bool isPointerGrabbed() const;
    //! True when a shell layer is under \a position, so the pointer is ours.
    bool coversPoint(const QPoint &position) const;
    Qt::CursorShape cursorShape(const QPoint &position) const;

Q_SIGNALS:
    void damaged();
    void quitRequested();
    //! A preference application, by its desktop id, was started or raised.
    void preferencesRequested(const QString &desktopId);
    //! An installed application was started from its Deskbar pin.
    void pinnedApplicationLaunched(const QString &desktopId);

private:
    bool eventFilter(QObject *watched, QEvent *event) override;
    //! Which corner of the menu the anchor point pins.
    enum class MenuCorner { TopLeft, TopRight };

    void relayout();
    void addDamage(const QRegion &region);
    void syncWindowList();
    void openRunningApplicationMenu(QString applicationId, const QPoint &anchor);
    void openMenu(const QPoint &anchor, MenuCorner corner);
    void openStatusMenu(StatusNotifierItemProxy *item, const QPoint &anchor);
    void showStatusMenu();
    void showMenuItems(const QList<MenuItem> &items, const QPoint &anchor, MenuCorner corner, bool applicationMenu);
    void positionMenu();
    void openCustomMenu(const QList<MenuItem> &items, const QPoint &anchor, std::function<void(int)> onTriggered);
    void showToolTip(const QIcon &icon, const QString &title, const QString &subTitle, const QPoint &anchor);
    void hideToolTip();
    void showStatusToolTip(StatusNotifierItemProxy *item, const QPoint &anchor);
    void hideStatusToolTip();
    void closeMenu();
    void activateMenuItem(int id);
    ShellWidget *layerAt(const QPoint &position, QPoint *layerLocal) const;
    void deliverMouse(QWidget *target, QEvent::Type type, const QPoint &local, const QPoint &global,
                      Qt::MouseButton button, Qt::MouseButtons buttons);
    void setHoverLayer(ShellWidget *layer);
    void setHoverTarget(QWidget *target);
    void reloadMenu();
    void prepareLauncher();
    void openDesktopMenu(const QPoint &position);
    void launchPreferences(const QString &desktopId, const QString &name);

    /*!
     * What the shell knows of a Wayland app_id or a desktop id: the key the
     * Deskbar groups windows under and pins by - the desktop id when the
     * application is installed, so that a pin finds its windows - and the name
     * and icon to show. launchable is false when nothing could start it again.
     */
    struct KnownApplication
    {
        QString key;
        QString name;
        QIcon icon;
        bool launchable = false;
    };
    KnownApplication knownApplication(const QString &applicationId) const;
    const ApplicationEntry *findApplication(const QString &applicationId) const;
    //! Start the application a pin names, unless it is already starting.
    void launchPinned(const QString &key);
    //! The launcher's menu for one of its items: open, pin or unpin.
    void openLauncherItemMenu(int itemId, const QPoint &anchor);
    void showDesktop();
    void openUrl(const QUrl &url);

    wm::WindowManager *m_windowManager = nullptr;
    Session *m_session = nullptr;
    HelperSupervisor *m_polkitAgent = nullptr;
    HelperSupervisor *m_sshAgent = nullptr; // the plain ssh-agent, when B.Secret's is turned off
    void startPolkitAgent();
    void startSshAgent(bool bsecret);
    // B.Secret's prompts (null without B.Secret): the topmost layer while one is up, and modal.
    bsecret::session::Channel *m_secretChannel = nullptr;
    SecretPromptView *m_secretPrompt = nullptr;
    SecretMarkApplet *m_secretMark = nullptr; // in the Deskbar's tray; the same mark is on the prompts
    bool m_secretPromptVisible = false;
    QRect m_secretPromptGeometry;
    void startSecretService();
    void showSecretPrompt();
    void placeSecretPrompt();
    void closeSecretPrompt();
    StatusNotifierManager *m_statusNotifierManager = nullptr;
    Deskbar *m_deskbar = nullptr;
    MenuView *m_menu = nullptr;
    ToolTipView *m_toolTip = nullptr;
    AudioManagerView *m_audioManager = nullptr;
    NotificationManagerView *m_notificationManager = nullptr;
    platform::DisplayManager *m_displayManager = nullptr;
    Desktop *m_desktop = nullptr;
    DesktopService *m_desktopService = nullptr;
    DisplayService *m_displayService = nullptr;
    //! Applications being started, so that a second click does not start another copy.
    QHash<QString, QElapsedTimer> m_launches;
    QStringList m_pinned;
    DesktopView *m_desktopView = nullptr;
    QHash<QPoint, DesktopView *> m_backdrops;
    bool m_desktopFocused = false;
    QList<QPointer<wm::Window>> m_hiddenWindows;
    QPointer<wm::Window> m_desktopPreviousActive;
    QRect m_outputGeometry;

    QSize m_outputSize;
    QRect m_deskbarGeometry;
    QRect m_menuGeometry;
    QRect m_toolTipGeometry;
    QRect m_audioManagerGeometry;
    QRect m_notificationManagerGeometry;
    QPoint m_menuAnchor;
    MenuCorner m_menuCorner = MenuCorner::TopLeft;
    bool m_menuVisible = false;
    bool m_launcherPrepared = false;
    bool m_toolTipVisible = false;
    bool m_audioManagerVisible = false;
    bool m_notificationManagerVisible = false;
    bool m_desktopMenuPending = false;
    QPointer<DBusMenuModel> m_activeDBusMenu;
    std::function<void(int)> m_customMenuHandler;
    QString m_runningApplicationMenuId;
    QPoint m_statusMenuAnchor;
    QHash<QString, QList<QPointer<wm::Window>>> m_runningApplications;

    QRegion m_damage;
    QPoint m_pointerPosition;
    QPointer<QWidget> m_pointerTarget;
    QPointer<QWidget> m_lastClickTarget;
    QElapsedTimer m_clickTimer;
    QPoint m_lastClickPosition;
    Qt::MouseButton m_lastClickButton = Qt::NoButton;
    QPointer<QWidget> m_keyboardTarget;
    ShellWidget *m_pointerLayer = nullptr;
    ShellWidget *m_hoverLayer = nullptr;
    QPointer<QWidget> m_hoverTarget;
    QList<MenuItem> m_menuItems;
};

} // namespace shell
} // namespace bqs
