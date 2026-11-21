#include "shell/Shell.hpp"
#include "shell/DisplaySettingsView.hpp"
#include "shell/Desktop.hpp"
#include "shell/DesktopSettingsView.hpp"

#include "decorations/BeLook.hpp"
#include "shell/MenuView.hpp"
#include "shell/Session.hpp"
#include "shell/ShellWidget.hpp"
#include "shell/ToolTipView.hpp"
#include "shell/applications/ApplicationIcon.hpp"
#include "shell/applications/ApplicationRegistry.hpp"
#include "shell/applications/DesktopMenu.hpp"
#include "shell/audio/AudioService.hpp"
#include "shell/deskbar/AudioManagerView.hpp"
#include "shell/deskbar/Deskbar.hpp"
#include "shell/deskbar/NotificationManagerView.hpp"
#include "shell/deskbar/RunningAppWidget.hpp"
#include "shell/notifications/NotificationService.hpp"
#include "shell/statusnotifier/DBusMenuModel.hpp"
#include "shell/statusnotifier/StatusNotifierItemProxy.hpp"
#include "shell/statusnotifier/StatusNotifierManager.hpp"
#include "wm/Window.hpp"
#include "wm/WindowManager.hpp"

#include <QCoreApplication>
#include <QApplication>
#include <QDir>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QTimer>
#include <QUrl>
#include <limits>

namespace bqs::shell {
namespace {

//! Menu item ids at or above zero index into the session's application list.
constexpr int kQuitItemId = -2;
constexpr int kDisplaysItemId = std::numeric_limits<int>::max();
constexpr int kShowAllWindowsItemId = -3;
constexpr int kHideAllWindowsItemId = -4;
constexpr int kCloseApplicationItemId = -5;
constexpr int kDesktopItemId = std::numeric_limits<int>::max() - 1;

} // namespace

Shell::Shell(wm::WindowManager *windowManager, const QString &waylandSocket, QObject *parent)
    : QObject(parent), m_windowManager(windowManager)
{
    m_session = new Session(waylandSocket, this);
    m_desktop = new Desktop({}, {}, this);
    m_desktopView = new DesktopView(m_desktop, true);
    m_desktopView->show();
    connect(this, &QObject::destroyed, m_desktopView, &QObject::deleteLater);
    connect(m_desktopView, &ShellWidget::damaged, this, [this](const QRegion &region) {
        addDamage(region.translated(m_outputGeometry.topLeft()));
    });
    connect(m_desktop, &Desktop::changed, this, [this] {
        addDamage(m_displayManager ? m_displayManager->desktopGeometry() : m_outputGeometry);
    });
    connect(m_desktopView, &DesktopView::activated, this, [this](const QUrl &url, const std::optional<ApplicationEntry> &application) {
        m_desktopFocused = false;
        if (application)
            m_session->launch(*application);
        else
            openUrl(url);
    });
    m_statusNotifierManager = new StatusNotifierManager(this);

    m_deskbar = new Deskbar(m_statusNotifierManager);
    m_deskbar->installEventFilter(this);
    m_deskbar->show();
    m_menu = new MenuView;
    m_toolTip = new ToolTipView;
    m_toolTip->hide();
    m_audioManager = new AudioManagerView(audio::AudioService::instance());
    m_audioManager->hide();
    m_notificationManager = new NotificationManagerView(notifications::NotificationService::instance());
    m_notificationManager->hide();

    // A layer reports damage in its own coordinates.
    const auto onOutput = [](const QRegion &region, const QRect &geometry) {
        return region.translated(geometry.topLeft()) & QRegion(geometry);
    };
    connect(m_deskbar, &ShellWidget::damaged, this, [this, onOutput](const QRegion &region) {
        addDamage(onOutput(region, m_deskbarGeometry));
    });
    connect(m_menu, &ShellWidget::damaged, this, [this, onOutput](const QRegion &region) {
        if (m_menuVisible)
            addDamage(onOutput(region, m_menuGeometry));
    });
    connect(m_toolTip, &ShellWidget::damaged, this, [this, onOutput](const QRegion &region) {
        if (m_toolTipVisible)
            addDamage(onOutput(region, m_toolTipGeometry));
    });
    connect(m_audioManager, &ShellWidget::damaged, this, [this, onOutput](const QRegion &region) {
        if (m_audioManagerVisible)
            addDamage(onOutput(region, m_audioManagerGeometry));
    });
    connect(m_notificationManager, &ShellWidget::damaged, this, [this, onOutput](const QRegion &region) {
        if (m_notificationManagerVisible)
            addDamage(onOutput(region, m_notificationManagerGeometry));
    });
    connect(m_deskbar, &Deskbar::logoClicked, this, [this] {
        if (m_menuVisible) {
            closeMenu();
            return;
        }
        // The reference opens the Be menu beside the Deskbar, not over it.
        openMenu(m_deskbarGeometry.topLeft(), MenuCorner::TopRight);
    });
    connect(m_deskbar, &Deskbar::applicationActivated, this, [this](const QString &applicationId) {
        const QList<QPointer<wm::Window>> windows = m_runningApplications.value(applicationId);
        wm::Window *active = m_windowManager->activeWindow();
        if (active && windows.contains(active)) {
            m_windowManager->setMinimized(active, true);
            return;
        }
        for (auto it = windows.crbegin(); it != windows.crend(); ++it) {
            if (*it && !(*it)->isMinimized()) {
                m_windowManager->activate(*it);
                return;
            }
        }
        for (auto it = windows.crbegin(); it != windows.crend(); ++it) {
            if (*it) {
                m_windowManager->activate(*it);
                return;
            }
        }
    });
    connect(m_deskbar, &Deskbar::widthChanged, this, [this](int) {
        relayout();
    });
    connect(m_deskbar, &Deskbar::applicationMenuRequested, this, &Shell::openRunningApplicationMenu);
    connect(m_deskbar, &Deskbar::statusItemActivated, this, [this](StatusNotifierItemProxy *item) {
        if (item)
            m_windowManager->activateMinimizedForProcess(item->processId());
    });
    connect(m_deskbar, &Deskbar::statusMenuRequested, this, &Shell::openStatusMenu);
    connect(m_deskbar, &Deskbar::statusToolTipRequested, this, &Shell::showStatusToolTip);
    connect(m_deskbar, &Deskbar::statusToolTipHidden, this, &Shell::hideStatusToolTip);
    connect(m_deskbar, &Deskbar::customMenuRequested, this, &Shell::openCustomMenu);
    connect(m_deskbar, &Deskbar::toolTipRequested, this, &Shell::showToolTip);
    connect(m_deskbar, &Deskbar::toolTipHidden, this, &Shell::hideToolTip);
    connect(m_deskbar, &Deskbar::audioManagerRequested, this, &Shell::toggleAudioManager);
    connect(m_audioManager, &AudioManagerView::closeRequested, this, &Shell::closeAudioManager);
    connect(m_deskbar, &Deskbar::notificationManagerRequested, this, &Shell::toggleNotificationManager);
    connect(m_notificationManager, &NotificationManagerView::closeRequested, this, &Shell::closeNotificationManager);
    connect(m_menu, &MenuView::triggered, this, &Shell::activateMenuItem);
    connect(m_menu, &MenuView::dismissed, this, &Shell::closeMenu);
    connect(m_windowManager, &wm::WindowManager::windowListChanged, this, &Shell::syncWindowList);
    connect(m_windowManager, &wm::WindowManager::activeWindowChanged, this, [this](wm::Window *window) {
        if (window)
            m_desktopFocused = false;
    });
    connect(m_windowManager, &wm::WindowManager::fullscreenChanged, this, [this](bool hasFullscreen) {
        m_deskbar->setPaused(hasFullscreen);
    });
    connect(m_session, &Session::applicationsChanged, this, [this] {
        reloadMenu();
        if (m_menuVisible && !m_activeDBusMenu && !m_customMenuHandler)
            openMenu(m_menuAnchor, m_menuCorner);
        else if (!m_menuVisible) {
            prepareLauncher();
            QTimer::singleShot(0, this, [this] {
                if (!m_menuVisible && m_menu->mode() == MenuView::Mode::Launcher)
                    m_menu->backingImage(1.0);
            });
        }
    });

    reloadMenu();
    prepareLauncher();
    m_menu->show();
    QTimer::singleShot(0, this, [this] {
        if (!m_menuVisible && m_menu->mode() == MenuView::Mode::Launcher)
            m_menu->backingImage(1.0);
    });
    syncWindowList();
}

void Shell::setOutputSize(const QSize &size)
{
    setOutputGeometry(QRect(QPoint(), size));
}

bool Shell::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_deskbar && event->type() == QEvent::LayoutRequest)
        relayout();
    if (watched == m_deskbar && event->type() == QEvent::Resize && !m_outputSize.isEmpty()) {
        const QRect previous = m_deskbarGeometry;
        m_deskbarGeometry.setSize(static_cast<QResizeEvent *>(event)->size());
        addDamage(QRegion(previous) | m_deskbarGeometry);
    }
    return QObject::eventFilter(watched, event);
}

void Shell::setOutputGeometry(const QRect &geometry)
{
    if (m_outputGeometry == geometry)
        return;
    m_outputGeometry = geometry;
    m_outputSize = geometry.size();
    m_deskbar->setMaxWidth((std::max)(Deskbar::kDeskbarMinWidth, geometry.width() / 2));
    relayout();
}

void Shell::setDisplayManager(platform::DisplayManager *manager)
{
    m_displayManager = manager;
    connect(manager, &platform::DisplayManager::changed, this, &Shell::relayout);
    m_displaySettings = new DisplaySettingsView(manager);
    m_displaySettings->hide();
    connect(this, &QObject::destroyed, m_displaySettings, &QObject::deleteLater);
    connect(m_displaySettings, &DisplaySettingsView::closeRequested, this, &Shell::closeDisplaySettings);
    connect(m_displaySettings, &ShellWidget::damaged, this, [this](const QRegion &region) {
        if (m_displaySettingsVisible)
            addDamage(region.translated(m_displaySettingsGeometry.topLeft()));
    });
    reloadMenu();
}

void Shell::openDisplaySettings()
{
    if (!m_displaySettings)
        return;
    closeMenu();
    closeDesktopSettings();
    closeAudioManager();
    closeNotificationManager();
    hideToolTip();
    m_displaySettingsVisible = true;
    m_displaySettings->refresh();
    m_displaySettings->show();
    relayout();
    m_displaySettings->setFocus();
    addDamage(m_displaySettingsGeometry);
}

void Shell::closeDisplaySettings()
{
    if (!m_displaySettingsVisible)
        return;
    if (m_displayManager->previewPending()) {
        QString error;
        if (!m_displayManager->revert(&error))
            return;
    }
    m_displaySettingsVisible = false;
    m_displaySettings->hide();
    m_keyboardTarget = nullptr;
    m_pointerTarget = nullptr;
    m_pointerLayer = nullptr;
    addDamage(m_displaySettingsGeometry);
}

QColor Shell::desktopColor() const
{
    return m_desktop->options().color;
}

DesktopView *Shell::desktopView(const QRect &output)
{
    if (output == m_outputGeometry)
        return m_desktop->options().icons || !m_desktop->wallpaper().isNull() ? m_desktopView : nullptr;
    if (m_desktop->wallpaper().isNull())
        return nullptr;
    return m_backdrops.value(output.topLeft());
}

void Shell::openDesktopSettings()
{
    closeDisplaySettings();
    if (m_displaySettingsVisible)
        return;
    closeMenu();
    closeAudioManager();
    closeNotificationManager();
    hideToolTip();
    if (!m_desktopSettings) {
        m_desktopSettings = new DesktopSettingsView(m_desktop, m_session);
        connect(this, &QObject::destroyed, m_desktopSettings, &QObject::deleteLater);
        connect(m_desktopSettings, &DesktopSettingsView::closeRequested, this, &Shell::closeDesktopSettings);
        connect(m_desktopSettings, &DesktopSettingsView::dragStarted, this, [this](const QPoint &position) {
            m_desktopDragOffset = position - m_desktopSettingsGeometry.topLeft();
        });
        connect(m_desktopSettings, &DesktopSettingsView::dragMoved, this, [this](const QPoint &position) {
            const QRect previous = m_desktopSettingsGeometry;
            QRect bounds = m_windowManager->outputGeometryAt(position);
            if (bounds.isEmpty()) bounds = m_outputGeometry;
            QPoint topLeft = position - m_desktopDragOffset;
            topLeft.setX(qBound(bounds.left(), topLeft.x(), qMax(bounds.left(), bounds.right() + 1 - previous.width())));
            topLeft.setY(qBound(bounds.top(), topLeft.y(), qMax(bounds.top(), bounds.bottom() + 1 - previous.height())));
            m_desktopSettingsGeometry.moveTopLeft(topLeft);
            addDamage(QRegion(previous) | m_desktopSettingsGeometry);
        });
        connect(m_desktopSettings, &ShellWidget::damaged, this, [this](const QRegion &region) {
            if (m_desktopSettingsVisible)
                addDamage(region.translated(m_desktopSettingsGeometry.topLeft()));
        });
    }
    m_desktopSettings->refresh();
    m_desktopSettingsGeometry = QRect();
    m_desktopSettingsVisible = true;
    m_desktopSettings->show();
    relayout();
    m_desktopSettings->setFocus();
}

void Shell::closeDesktopSettings()
{
    if (!m_desktopSettingsVisible)
        return;
    m_desktopSettingsVisible = false;
    m_desktopSettings->hide();
    m_keyboardTarget = nullptr;
    m_pointerTarget = nullptr;
    m_pointerLayer = nullptr;
    addDamage(m_desktopSettingsGeometry);
}

void Shell::openUrl(const QUrl &url)
{
    ApplicationEntry opener;
    opener.id = QStringLiteral("bqs-open");
    opener.name = tr("Open file");
    opener.exec = QStringLiteral("xdg-open %u");
    // Reuse the session's argument expansion and environment; no shell quoting.
    m_session->launch(opener, {url});
}

void Shell::showDesktop()
{
    closeMenu();
    if (!m_hiddenWindows.isEmpty()) {
        const auto windows = std::exchange(m_hiddenWindows, {});
        const auto active = m_desktopPreviousActive;
        for (const auto &window : windows) {
            if (window && m_windowManager->windowsInCreationOrder().contains(window))
                m_windowManager->setMinimized(window, false);
        }
        if (active && m_windowManager->windowsInCreationOrder().contains(active))
            m_windowManager->activate(active);
        m_desktopFocused = false;
        return;
    }
    m_desktopPreviousActive = m_windowManager->activeWindow();
    for (auto *window : m_windowManager->windowsInCreationOrder()) {
        if (!window->isMinimized())
            m_hiddenWindows.append(window);
    }
    for (const auto &window : std::as_const(m_hiddenWindows)) {
        if (window)
            m_windowManager->setMinimized(window, true);
    }
    m_desktopFocused = true;
}

void Shell::openDesktopMenu(const QPoint &position)
{
    const QList<MenuItem> items = {
        MenuItem::action(tr("Applications…"), 0),
        MenuItem::action(tr("Desktop settings…"), 1),
        MenuItem::action(tr("Open Desktop folder"), 2),
        MenuItem::action(tr("Open Home"), 3),
        MenuItem::action(tr("Terminal"), 4),
        MenuItem::divider(),
        MenuItem::action(m_hiddenWindows.isEmpty() ? tr("Show Desktop    Super+D") : tr("Restore windows    Super+D"), 5)
    };
    openCustomMenu(items, position, [this, position](int id) {
        switch (id) {
        case 0: openMenu(position, MenuCorner::TopLeft); break;
        case 1: openDesktopSettings(); break;
        case 2:
            QDir().mkpath(m_desktop->directory());
            openUrl(QUrl::fromLocalFile(m_desktop->directory()));
            break;
        case 3: openUrl(QUrl::fromLocalFile(QDir::homePath())); break;
        case 4: {
            ApplicationEntry terminal;
            terminal.id = QStringLiteral("bqs-terminal");
            terminal.name = tr("Terminal");
            terminal.exec = QStringLiteral("x-terminal-emulator");
            m_session->launch(terminal);
            break;
        }
        case 5: showDesktop(); break;
        }
    });
}

void Shell::setX11Display(const QString &display)
{
    m_session->setX11Display(display);
}

QList<Shell::Layer> Shell::layers() const
{
    QList<Layer> result;
    if (!m_deskbarGeometry.isEmpty())
        result.append({ m_deskbar, m_deskbarGeometry });
    if (m_menuVisible)
        result.append({ m_menu, m_menuGeometry });
    if (m_audioManagerVisible)
        result.append({ m_audioManager, m_audioManagerGeometry });
    if (m_notificationManagerVisible)
        result.append({ m_notificationManager, m_notificationManagerGeometry });
    if (m_displaySettingsVisible)
        result.append({m_displaySettings, m_displaySettingsGeometry});
    if (m_desktopSettingsVisible)
        result.append({m_desktopSettings, m_desktopSettingsGeometry});
    if (m_toolTipVisible)
        result.append({ m_toolTip, m_toolTipGeometry, true, false });
    return result;
}

bool Shell::handlePointerPress(const QPoint &position, Qt::MouseButton button)
{
    const auto previousClickTarget = std::exchange(m_lastClickTarget, {});
    m_desktopFocused = false;
    m_pointerPosition = position;
    m_keyboardTarget = nullptr;
    hideStatusToolTip();
    QPoint local;
    ShellWidget *layer = layerAt(position, &local);

    if (m_displaySettingsVisible && layer != m_displaySettings)
        return true;
    if (m_desktopSettingsVisible && layer != m_desktopSettings)
        return true;

    if (m_menuVisible && layer != m_menu) {
        // A click that dismisses a menu is swallowed, so it cannot also land in
        // whatever the menu was covering.
        closeMenu();
        return true;
    }
    if (m_audioManagerVisible && layer != m_audioManager) {
        closeAudioManager();
        return true;
    }
    if (m_notificationManagerVisible && layer != m_notificationManager) {
        closeNotificationManager();
        return true;
    }

    if (!layer)
        return false;

    m_pointerLayer = layer;
    QWidget *child = layer->childAt(local);
    m_pointerTarget = child ? child : static_cast<QWidget *>(layer);
    m_keyboardTarget = m_pointerTarget;
    if (layer == m_displaySettings || layer == m_desktopSettings) {
        QWidget *focus = m_pointerTarget;
        while (focus != layer && focus->focusPolicy() == Qt::NoFocus)
            focus = focus->parentWidget();
        if (focus->focusPolicy() != Qt::NoFocus)
            focus->setFocus(Qt::MouseFocusReason);
    }
    const bool doubleClick = button == Qt::LeftButton && previousClickTarget == m_pointerTarget
        && m_lastClickButton == button && m_clickTimer.isValid()
        && m_clickTimer.elapsed() <= QApplication::doubleClickInterval()
        && (position - m_lastClickPosition).manhattanLength() <= QApplication::startDragDistance();
    if (doubleClick) {
        m_clickTimer.invalidate();
    } else {
        m_lastClickTarget = m_pointerTarget;
        m_lastClickPosition = position;
        m_lastClickButton = button;
        m_clickTimer.start();
    }
    deliverMouse(m_pointerTarget, doubleClick ? QEvent::MouseButtonDblClick : QEvent::MouseButtonPress,
                 m_pointerTarget->mapFrom(layer, local), position, button,
                 button);
    return true;
}

bool Shell::handlePointerMove(const QPoint &position)
{
    m_pointerPosition = position;
    QPoint local;
    ShellWidget *layer = layerAt(position, &local);
    setHoverLayer(layer);
    QWidget *hoverTarget = nullptr;
    if (layer) {
        QWidget *child = layer->childAt(local);
        hoverTarget = child ? child : static_cast<QWidget *>(layer);
    }
    setHoverTarget(hoverTarget);

    // If a widget has grabbed the pointer (e.g. scrollbar, button, view),
    // it MUST receive the drag move events.
    if (m_pointerTarget && m_pointerLayer) {
        const QRect layerGeom = (m_pointerLayer == m_displaySettings) ? m_displaySettingsGeometry
                              : (m_pointerLayer == m_desktopSettings) ? m_desktopSettingsGeometry
                              : (m_pointerLayer == m_notificationManager) ? m_notificationManagerGeometry
                              : (m_pointerLayer == m_menu) ? m_menuGeometry
                              : (m_pointerLayer == m_audioManager) ? m_audioManagerGeometry
                              : m_deskbarGeometry;
        QPoint layerLocal = position - layerGeom.topLeft();
        deliverMouse(m_pointerTarget, QEvent::MouseMove, m_pointerTarget->mapFrom(m_pointerLayer, layerLocal), position,
                     Qt::NoButton, Qt::LeftButton);
        return true;
    }

    // An open popup menu takes over a drag as soon as the pointer enters it, so the
    // BeOS press-drag-release gesture picks an item.
    if (m_menuVisible && layer == m_menu && m_menu->mode() == MenuView::Mode::Popup) {
        deliverMouse(m_menu, QEvent::MouseMove, local, position, Qt::NoButton, Qt::LeftButton);
        return true;
    }

    if (!layer)
        return false;

    QWidget *child = layer->childAt(local);
    QWidget *target = child ? child : static_cast<QWidget *>(layer);
    deliverMouse(target, QEvent::MouseMove, target->mapFrom(layer, local), position, Qt::NoButton, Qt::NoButton);
    return true;
}

bool Shell::handlePointerRelease(const QPoint &position, Qt::MouseButton button)
{
    m_pointerPosition = position;
    // A menu is opened by the release, never by the press: a menu that appeared
    // under the pointer on press would be dismissed by its own release.
    if (m_desktopMenuPending) {
        m_desktopMenuPending = false;
        if (button == Qt::RightButton) {
            openDesktopMenu(position);
            return true;
        }
    }

    QPoint local;
    ShellWidget *layer = layerAt(position, &local);

    if (m_pointerTarget && m_pointerLayer) {
        QWidget *target = m_pointerTarget;
        ShellWidget *pointerLayer = m_pointerLayer;
        m_pointerTarget = nullptr;
        m_pointerLayer = nullptr;

        const QRect layerGeometry = (pointerLayer == m_displaySettings) ? m_displaySettingsGeometry
                                  : (pointerLayer == m_desktopSettings) ? m_desktopSettingsGeometry
                                  : (pointerLayer == m_menu) ? m_menuGeometry
                                  : (pointerLayer == m_audioManager) ? m_audioManagerGeometry
                                  : (pointerLayer == m_notificationManager) ? m_notificationManagerGeometry
                                  : m_deskbarGeometry;
        deliverMouse(target, QEvent::MouseButtonRelease, target->mapFrom(pointerLayer, position - layerGeometry.topLeft()),
                     position, button, Qt::NoButton);
        return true;
    }

    if (m_menuVisible && layer == m_menu && m_menu->mode() == MenuView::Mode::Popup) {
        m_pointerTarget = nullptr;
        m_pointerLayer = nullptr;
        deliverMouse(m_menu, QEvent::MouseButtonRelease, local, position, button, Qt::NoButton);
        return true;
    }

    return layer != nullptr;
}

bool Shell::handleMouseWheel(const QPoint &angleDelta)
{
    if (m_menuVisible && m_hoverLayer == m_menu
            && m_menu->scroll(angleDelta.y(), m_pointerPosition - m_menuGeometry.topLeft()))
        return true;

    QPoint local;
    ShellWidget *layer = layerAt(m_pointerPosition, &local);
    if (layer) {
        QWidget *child = layer->childAt(local);
        QWidget *target = child ? child : static_cast<QWidget *>(layer);
        if (target) {
            const QPoint targetLocal = target->mapFrom(layer, local);
            QWheelEvent wheelEvent(targetLocal, m_pointerPosition, QPoint(), angleDelta,
                                   Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(target, &wheelEvent);
            if (wheelEvent.isAccepted())
                return true;
        }
    }

    return false;
}

bool Shell::handleDesktopPress(const QPoint &position, Qt::MouseButton button)
{
    m_keyboardTarget = nullptr;
    m_desktopFocused = true;

    if (m_menuVisible) {
        closeMenu();
        return true;
    }
    if (m_audioManagerVisible) {
        closeAudioManager();
        return true;
    }
    if (m_notificationManagerVisible) {
        closeNotificationManager();
        return true;
    }

    if (button == Qt::LeftButton) {
        m_desktopView->press(position - m_outputGeometry.topLeft());
        return true;
    }
    if (button != Qt::RightButton)
        return false;

    m_desktopMenuPending = true;
    return true;
}

bool Shell::handleKeyPress(QKeyEvent *event)
{
    if (m_desktopSettingsVisible) {
        if (event->key() == Qt::Key_Escape)
            m_desktopSettings->escape();
        else {
            QWidget *target = m_desktopSettings->focusWidget();
            QCoreApplication::sendEvent(target ? target : m_desktopSettings, event);
        }
        return true;
    }
    if (m_displaySettingsVisible) {
        if (event->key() == Qt::Key_Escape) {
            closeDisplaySettings();
        } else {
            QWidget *target = m_displaySettings->focusWidget();
            QCoreApplication::sendEvent(target ? target : m_displaySettings, event);
        }
        return true;
    }
    if (m_menuVisible)
        return m_menu->handleKey(event);
    if (event->key() == Qt::Key_D && event->modifiers() == Qt::MetaModifier) {
        if (!event->isAutoRepeat())
            showDesktop();
        return true;
    }
    if (m_desktopFocused && !m_audioManagerVisible && !m_notificationManagerVisible) {
        if (event->key() == Qt::Key_Menu || (event->key() == Qt::Key_F10 && event->modifiers() == Qt::ShiftModifier)) {
            openDesktopMenu(m_outputGeometry.topLeft() + QPoint(20, 20));
            return true;
        }
        if (m_desktopView->handleKey(event))
            return true;
    }
    if (event->key() == Qt::Key_Menu
        || (event->key() == Qt::Key_F10 && event->modifiers() == Qt::ShiftModifier)) {
        // Only a Deskbar row that received input owns this shortcut; client
        // windows must keep their own Menu / Shift+F10 context-menu handling.
        auto *target = qobject_cast<RunningAppWidget *>(m_keyboardTarget.data());
        if (target) {
            const QPoint anchor = m_deskbarGeometry.topLeft() + target->mapTo(m_deskbar, QPoint());
            openRunningApplicationMenu(target->applicationId(), anchor);
            return true;
        }
    }
    if (m_audioManagerVisible) {
        if (event->key() == Qt::Key_Escape) {
            closeAudioManager();
            return true;
        }
    }
    if (m_notificationManagerVisible) {
        if (event->key() == Qt::Key_Escape) {
            closeNotificationManager();
            return true;
        }
    }

    // Clicking the desktop owns keyboard input until another client/layer is
    // activated; ordinary typing must not reach the previously active client.
    return m_desktopFocused;
}

bool Shell::handleKeyRelease(QKeyEvent *event)
{
    if (m_desktopSettingsVisible) {
        QWidget *target = m_desktopSettings->focusWidget();
        QCoreApplication::sendEvent(target ? target : m_desktopSettings, event);
        return true;
    }
    if (!m_displaySettingsVisible)
        return false;
    QWidget *target = m_displaySettings->focusWidget();
    QCoreApplication::sendEvent(target ? target : m_displaySettings, event);
    return true;
}

bool Shell::isPointerGrabbed() const
{
    return !m_pointerTarget.isNull();
}

QRegion Shell::takeDamage()
{
    QRegion result = m_damage;
    m_damage = QRegion();
    return result;
}

void Shell::addDamage(const QRegion &region)
{
    m_damage |= region;
    emit damaged();
}

bool Shell::coversPoint(const QPoint &position) const
{
    return layerAt(position, nullptr) != nullptr;
}

Qt::CursorShape Shell::cursorShape(const QPoint &position) const
{
    if (m_pointerTarget)
        return m_pointerTarget->cursor().shape();

    QPoint local;
    ShellWidget *layer = layerAt(position, &local);
    if (!layer)
        return Qt::ArrowCursor;

    QWidget *child = layer->childAt(local);
    QWidget *target = child ? child : static_cast<QWidget *>(layer);
    return target ? target->cursor().shape() : Qt::ArrowCursor;
}

void Shell::relayout()
{
    if (m_outputSize.isEmpty())
        return;
    m_desktopView->resize(m_outputSize);
    // Prepare output backdrops during layout so rendering only reads caches.
    if (m_displayManager) {
        for (const auto &output : m_displayManager->configurations()) {
            if (!output.enabled || output.geometry() == m_outputGeometry)
                continue;
            auto *&view = m_backdrops[output.position];
            if (!view) {
                view = new DesktopView(m_desktop, false);
                connect(this, &QObject::destroyed, view, &QObject::deleteLater);
                view->show();
            }
            view->resize(output.geometry().size());
        }
    }
    if (m_desktopSettingsVisible) {
        m_damage |= m_desktopSettingsGeometry;
        const QSize size = m_desktopSettings->sizeHint().boundedTo(m_outputSize);
        if (m_desktopSettingsGeometry.isEmpty())
            m_desktopSettingsGeometry = QRect(m_outputGeometry.center() - QPoint(size.width() / 2, size.height() / 2), size);
        else
            m_desktopSettingsGeometry.setSize(size);
        QRect bounds = m_windowManager->outputGeometryAt(m_desktopSettingsGeometry.center());
        if (bounds.isEmpty()) bounds = m_outputGeometry;
        QPoint topLeft = m_desktopSettingsGeometry.topLeft();
        topLeft.setX(qBound(bounds.left(), topLeft.x(), qMax(bounds.left(), bounds.right() + 1 - size.width())));
        topLeft.setY(qBound(bounds.top(), topLeft.y(), qMax(bounds.top(), bounds.bottom() + 1 - size.height())));
        m_desktopSettingsGeometry.moveTopLeft(topLeft);
        m_desktopSettings->resize(size);
        m_damage |= m_desktopSettingsGeometry;
    }

    const QRect previousDeskbar = m_deskbarGeometry;
    const int width = qMin(m_deskbar->preferredWidth(), m_outputSize.width());
    const int height = qMin(m_deskbar->preferredSize().height(), m_outputSize.height());
    m_deskbarGeometry = QRect(m_outputGeometry.right() + 1 - width, m_outputGeometry.top(), width, height);
    m_deskbar->resize(m_deskbarGeometry.size());
    if (previousDeskbar != m_deskbarGeometry)
        m_damage |= QRegion(previousDeskbar) | QRegion(m_deskbarGeometry);

    // The Deskbar floats above the window stack, so a zoomed window stops at its
    // edge instead of disappearing underneath it.
    m_windowManager->setAvailableFrameRect(
            QRect(m_outputGeometry.topLeft(), QSize(m_outputSize.width() - m_deskbarGeometry.width(), m_outputSize.height())));

    if (m_displaySettingsVisible) {
        m_damage |= m_displaySettingsGeometry;
        const QSize size = m_displaySettings->sizeHint().boundedTo(m_outputGeometry.size());
        m_displaySettingsGeometry = QRect(m_outputGeometry.center() - QPoint(size.width() / 2, size.height() / 2), size);
        m_displaySettings->resize(size);
        m_damage |= m_displaySettingsGeometry;
    }

    if (m_menuVisible) {
        if (!m_runningApplicationMenuId.isEmpty())
            openRunningApplicationMenu(m_runningApplicationMenuId, m_menuAnchor);
        else
            positionMenu();
    }

    emit damaged();
}

void Shell::syncWindowList()
{
    QList<RunningAppsArea::Application> applications;
    QHash<QString, qsizetype> indexById;
    m_runningApplications.clear();

    const auto registryEntry = [this](const QString &applicationId) -> const ApplicationEntry * {
        ApplicationRegistry *registry = m_session->applicationRegistry();
        if (const ApplicationEntry *entry = registry->findById(applicationId))
            return entry;
        if (!applicationId.endsWith(QLatin1String(".desktop"))) {
            if (const ApplicationEntry *entry = registry->findById(applicationId + QStringLiteral(".desktop")))
                return entry;
        }
        for (const ApplicationEntry &entry : registry->applications()) {
            if (entry.id.compare(applicationId, Qt::CaseInsensitive) == 0
                || entry.id.compare(applicationId + QStringLiteral(".desktop"), Qt::CaseInsensitive) == 0) {
                return &entry;
            }
        }
        return nullptr;
    };

    for (wm::Window *window : m_windowManager->windowsInCreationOrder()) {
        QString id = window->applicationId();
        if (id.isEmpty())
            id = QStringLiteral("window:%1").arg(quintptr(window), 0, 16);
        m_runningApplications[id].append(window);

        const auto found = indexById.constFind(id);
        if (found != indexById.cend()) {
            RunningAppsArea::Application &application = applications[*found];
            ++application.windowCount;
            application.active |= window == m_windowManager->activeWindow();
            continue;
        }

        const ApplicationEntry *entry = registryEntry(id);
        QString name = entry ? entry->name : window->title();
        if (name.isEmpty())
            name = id.startsWith(QLatin1String("window:")) ? QStringLiteral("Untitled") : id;
        const QIcon icon = entry ? applicationIcon(entry->icon) : QIcon();
        indexById.insert(id, applications.size());
        applications.append({ id, name, icon, 1, window == m_windowManager->activeWindow() });
    }

    m_deskbar->setApplications(applications);
    relayout();
}

void Shell::openRunningApplicationMenu(QString applicationId, const QPoint &anchor)
{
    QList<QPointer<wm::Window>> windows;
    QList<MenuItem> items;
    bool hasVisible = false;
    bool hasHidden = false;
    for (const QPointer<wm::Window> &window : m_runningApplications.value(applicationId)) {
        if (!window)
            continue;
        const bool hidden = window->isMinimized();
        QString title = window->title();
        if (title.isEmpty())
            title = tr("Untitled window");
        items.append(MenuItem::action(hidden ? tr("Show %1").arg(title) : tr("Hide %1").arg(title),
                                      windows.size()));
        windows.append(window);
        hasVisible |= !hidden;
        hasHidden |= hidden;
    }
    if (windows.isEmpty()) {
        closeMenu();
        return;
    }

    items.append(MenuItem::divider());
    items.append(MenuItem::action(tr("Show all windows"), kShowAllWindowsItemId, hasHidden));
    items.append(MenuItem::action(tr("Hide all windows"), kHideAllWindowsItemId, hasVisible));
    items.append(MenuItem::divider());
    items.append(MenuItem::action(tr("Close app"), kCloseApplicationItemId));

    openCustomMenu(items, anchor, [this, windows](int id) {
        // Window changes can reenter the shell; the menu owns guarded snapshots.
        const auto managed = [this](const QPointer<wm::Window> &window) {
            return window && m_windowManager->windowsInCreationOrder().contains(window);
        };
        if (id >= 0 && id < windows.size()) {
            const QPointer<wm::Window> &window = windows.at(id);
            if (managed(window))
                m_windowManager->setMinimized(window, !window->isMinimized());
        } else if (id == kShowAllWindowsItemId || id == kHideAllWindowsItemId) {
            for (const QPointer<wm::Window> &window : windows) {
                if (managed(window))
                    m_windowManager->setMinimized(window, id == kHideAllWindowsItemId);
            }
        } else if (id == kCloseApplicationItemId) {
            // Close dialogs before their parents, through the normal client protocol.
            for (auto it = windows.crbegin(); it != windows.crend(); ++it) {
                if (managed(*it))
                    (*it)->sendClose();
            }
        }
    });
    m_runningApplicationMenuId = applicationId;
}

void Shell::openMenu(const QPoint &anchor, MenuCorner corner)
{
    m_activeDBusMenu = nullptr;
    m_customMenuHandler = nullptr;
    m_runningApplicationMenuId.clear();
    showMenuItems(m_menuItems, anchor, corner, true);
}

void Shell::prepareLauncher()
{
    if (m_launcherPrepared && m_menu->mode() == MenuView::Mode::Launcher)
        return;
    m_menu->setMenuCategories(m_session->desktopMenu().categories());
    m_menu->setLauncherItems(m_menuItems);
    m_menu->resize(m_menu->preferredSize());
    m_launcherPrepared = true;
}

void Shell::openStatusMenu(StatusNotifierItemProxy *item, const QPoint &anchor)
{
    m_customMenuHandler = nullptr;
    m_runningApplicationMenuId.clear();
    if (!item)
        return;
    DBusMenuModel *model = item->menuModel();
    if (!model) {
        item->contextMenu(anchor);
        return;
    }

    m_activeDBusMenu = model;
    m_statusMenuAnchor = anchor;
    connect(model, &DBusMenuModel::layoutChanged, this, &Shell::showStatusMenu, Qt::UniqueConnection);
    model->aboutToShow();
    if (!model->actions().isEmpty())
        showStatusMenu();
}

void Shell::showStatusMenu()
{
    if (!m_activeDBusMenu)
        return;
    QList<MenuItem> items;
    for (const DBusMenuModel::Action &action : m_activeDBusMenu->actions()) {
        if (action.separator)
            items.append(MenuItem::divider());
        else
            items.append(MenuItem::action(action.label, action.id, action.enabled, action.checked, action.depth,
                                          QIcon::fromTheme(action.iconName)));
    }
    if (items.isEmpty())
        return;
    showMenuItems(items, m_statusMenuAnchor, MenuCorner::TopRight, false);
}

void Shell::showMenuItems(const QList<MenuItem> &items, const QPoint &anchor, MenuCorner corner, bool applicationMenu)
{
    hideStatusToolTip();
    if (m_audioManagerVisible)
        closeAudioManager();
    if (m_notificationManagerVisible)
        closeNotificationManager();
    if (applicationMenu)
        prepareLauncher();
    else
        m_menu->setItems(items);

    m_menuAnchor = anchor;
    m_menuCorner = corner;
    m_menuVisible = true;
    m_menu->clearHighlight();
    m_deskbar->setMenuOpen(applicationMenu);
    positionMenu();
}

void Shell::positionMenu()
{
    const QRect screen = m_windowManager->outputGeometryAt(m_menuAnchor);
    const QSize preferred = m_menu->preferredSize();
    const QSize size = m_menu->mode() == MenuView::Mode::Popup ? preferred.boundedTo(screen.size()) : preferred.boundedTo(screen.size());
    m_menu->resize(size);

    QPoint topLeft = m_menuAnchor;
    if (m_menuCorner == MenuCorner::TopRight || topLeft.x() + size.width() > (screen.right() + 1))
        topLeft.setX(m_menuAnchor.x() - size.width());
    topLeft.setX(qBound(screen.left(), topLeft.x(), qMax(screen.left(), screen.right() + 1 - size.width())));
    topLeft.setY(qBound(screen.top(), topLeft.y(), qMax(screen.top(), screen.bottom() + 1 - size.height())));

    m_damage |= QRegion(m_menuGeometry);
    m_menuGeometry = QRect(topLeft, size);
    m_damage |= QRegion(m_menuGeometry);
    emit damaged();
}

void Shell::openCustomMenu(const QList<MenuItem> &items, const QPoint &anchor, std::function<void(int)> onTriggered)
{
    m_activeDBusMenu = nullptr;
    m_runningApplicationMenuId.clear();
    m_customMenuHandler = std::move(onTriggered);
    showMenuItems(items, anchor, MenuCorner::TopRight, false);
}

void Shell::showToolTip(const QIcon &icon, const QString &title, const QString &subTitle, const QPoint &anchor)
{
    const QRect screen = m_windowManager->outputGeometryAt(anchor);
    if (m_menuVisible)
        return;
    m_toolTip->setContent(icon, title, subTitle);
    const QSize size = m_toolTip->preferredSize();
    QPoint topLeft = anchor + QPoint(12, 18);
    if (topLeft.x() + size.width() > screen.right() + 1)
        topLeft.setX(anchor.x() - size.width() - 8);
    topLeft.setX(qBound(screen.left(), topLeft.x(), qMax(screen.left(), screen.right() + 1 - size.width())));
    topLeft.setY(qBound(screen.top(), topLeft.y(), qMax(screen.top(), screen.bottom() + 1 - size.height())));
    const QRect geometry(topLeft, size);
    if (m_toolTipVisible && geometry == m_toolTipGeometry)
        return;
    m_damage |= QRegion(m_toolTipGeometry);
    m_toolTipGeometry = geometry;
    m_toolTip->resize(size);
    m_toolTipVisible = true;
    m_toolTip->show();
    m_damage |= QRegion(m_toolTipGeometry);
    emit damaged();
}

void Shell::hideToolTip()
{
    if (!m_toolTipVisible)
        return;
    m_toolTipVisible = false;
    m_toolTip->hide();
    m_damage |= QRegion(m_toolTipGeometry);
    emit damaged();
}

void Shell::showStatusToolTip(StatusNotifierItemProxy *item, const QPoint &anchor)
{
    if (!item)
        return;
    showToolTip(item->toolTipIcon(), item->toolTipTitle(), item->toolTipSubTitle(), anchor);
}

void Shell::hideStatusToolTip()
{
    hideToolTip();
}

void Shell::closeMenu()
{
    if (!m_menuVisible)
        return;

    m_menuVisible = false;
    m_desktopMenuPending = false;
    m_customMenuHandler = nullptr;
    m_runningApplicationMenuId.clear();
    m_damage |= QRegion(m_menuGeometry);
    m_menu->clearHighlight();
    m_menu->resetLauncherSearch();
    m_deskbar->setMenuOpen(false);
    m_activeDBusMenu = nullptr;
    if (m_pointerLayer == m_menu) {
        m_pointerLayer = nullptr;
        m_pointerTarget = nullptr;
    }
    if (m_hoverLayer == m_menu)
        m_hoverLayer = nullptr;
    emit damaged();
}

void Shell::openAudioManager(const QPoint &anchor)
{
    if (m_menuVisible)
        closeMenu();
    if (m_notificationManagerVisible)
        closeNotificationManager();
    hideToolTip();

    const QSize size = m_audioManager->sizeHint();
    m_audioManager->resize(size);

    int x = m_deskbarGeometry.left() - size.width() - 2;
    int y = anchor.y();
    x = qBound(m_outputGeometry.left(), x, qMax(m_outputGeometry.left(), m_outputGeometry.right() + 1 - size.width()));
    y = qBound(m_outputGeometry.top(), y, qMax(m_outputGeometry.top(), m_outputGeometry.bottom() + 1 - size.height()));

    m_damage |= QRegion(m_audioManagerGeometry);
    m_audioManagerGeometry = QRect(QPoint(x, y), size);
    m_audioManagerVisible = true;
    m_audioManager->show();
    m_audioManager->refresh();
    m_damage |= QRegion(m_audioManagerGeometry);
    emit damaged();
}

void Shell::closeAudioManager()
{
    if (!m_audioManagerVisible)
        return;

    m_audioManagerVisible = false;
    m_audioManager->hide();
    m_damage |= QRegion(m_audioManagerGeometry);
    if (m_pointerLayer == m_audioManager) {
        m_pointerLayer = nullptr;
        m_pointerTarget = nullptr;
    }
    if (m_hoverLayer == m_audioManager)
        m_hoverLayer = nullptr;
    emit damaged();
}

void Shell::toggleAudioManager(const QPoint &anchor)
{
    if (m_audioManagerVisible)
        closeAudioManager();
    else
        openAudioManager(anchor);
}

void Shell::openNotificationManager(const QPoint &anchor)
{
    if (m_menuVisible)
        closeMenu();
    if (m_audioManagerVisible)
        closeAudioManager();
    hideToolTip();

    const QSize size = m_notificationManager->sizeHint();
    m_notificationManager->resize(size);

    int x = m_deskbarGeometry.left() - size.width() - 2;
    int y = anchor.y();
    x = qBound(m_outputGeometry.left(), x, qMax(m_outputGeometry.left(), m_outputGeometry.right() + 1 - size.width()));
    y = qBound(m_outputGeometry.top(), y, qMax(m_outputGeometry.top(), m_outputGeometry.bottom() + 1 - size.height()));

    m_damage |= QRegion(m_notificationManagerGeometry);
    m_notificationManagerGeometry = QRect(QPoint(x, y), size);
    m_notificationManagerVisible = true;
    m_notificationManager->show();
    m_notificationManager->refresh();
    m_damage |= QRegion(m_notificationManagerGeometry);
    emit damaged();
}

void Shell::closeNotificationManager()
{
    if (!m_notificationManagerVisible)
        return;

    m_notificationManagerVisible = false;
    m_notificationManager->hide();
    m_damage |= QRegion(m_notificationManagerGeometry);
    if (m_pointerLayer == m_notificationManager) {
        m_pointerLayer = nullptr;
        m_pointerTarget = nullptr;
    }
    if (m_hoverLayer == m_notificationManager)
        m_hoverLayer = nullptr;
    emit damaged();
}

void Shell::toggleNotificationManager(const QPoint &anchor)
{
    if (m_notificationManagerVisible)
        closeNotificationManager();
    else
        openNotificationManager(anchor);
}

void Shell::activateMenuItem(int id)
{
    QPointer<DBusMenuModel> dbusMenu = m_activeDBusMenu;
    auto customHandler = std::move(m_customMenuHandler);
    m_customMenuHandler = nullptr;
    closeMenu();

    if (customHandler) {
        customHandler(id);
        return;
    }

    if (dbusMenu) {
        dbusMenu->trigger(id);
        return;
    }

    if (id == kDisplaysItemId) {
        openDisplaySettings();
        return;
    }
    if (id == kDesktopItemId) {
        openDesktopSettings();
        return;
    }

    if (id == kQuitItemId) {
        emit quitRequested();
        return;
    }

    const QList<ApplicationEntry> &applications = m_session->applications();
    if (id >= 0 && id < applications.size())
        m_session->launch(applications.at(id));
}

ShellWidget *Shell::layerAt(const QPoint &position, QPoint *layerLocal) const
{
    const QList<Layer> stack = layers();
    for (auto it = stack.crbegin(); it != stack.crend(); ++it) {
        if (!it->acceptsInput)
            continue;
        if (!it->geometry.contains(position))
            continue;
        if (layerLocal)
            *layerLocal = position - it->geometry.topLeft();
        return it->widget;
    }
    return nullptr;
}

void Shell::deliverMouse(QWidget *target, QEvent::Type type, const QPoint &local, const QPoint &global,
                         Qt::MouseButton button, Qt::MouseButtons buttons)
{
    if (!target)
        return;

    QMouseEvent event(type, QPointF(local), QPointF(local), QPointF(global), button, buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &event);
}

void Shell::setHoverLayer(ShellWidget *layer)
{
    if (m_hoverLayer == layer)
        return;

    if (m_hoverLayer) {
        setHoverTarget(nullptr);
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(m_hoverLayer, &leave);
    }
    m_hoverLayer = layer;
    if (m_hoverLayer) {
        QEvent enter(QEvent::Enter);
        QCoreApplication::sendEvent(m_hoverLayer, &enter);
    }
}

void Shell::setHoverTarget(QWidget *target)
{
    if (m_hoverTarget == target)
        return;
    if (m_hoverTarget) {
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(m_hoverTarget, &leave);
    }
    m_hoverTarget = target;
    if (m_hoverTarget) {
        QEvent enter(QEvent::Enter);
        QCoreApplication::sendEvent(m_hoverTarget, &enter);
    }
}

void Shell::reloadMenu()
{
    m_launcherPrepared = false;
    m_menuItems.clear();
    m_menuItems.append(MenuItem::launcher(tr("Desktop"), tr("Background color, wallpaper and icons"), kDesktopItemId,
                                         {QStringLiteral("Settings")}, {tr("wallpaper"), tr("background"), tr("icons")},
                                         QIcon::fromTheme(QStringLiteral("preferences-desktop-wallpaper"))));
    if (m_displayManager)
        m_menuItems.append(MenuItem::launcher(tr("Displays"), tr("Resolution, refresh rate, layout and UI DPI"),
                                             kDisplaysItemId, {QStringLiteral("Settings")},
                                             {tr("screen"), tr("monitor"), tr("dpi")},
                                             QIcon::fromTheme(QStringLiteral("preferences-desktop-display"))));
    const QList<ApplicationEntry> &applications = m_session->applications();
    for (int index = 0; index < applications.size(); ++index) {
        const ApplicationEntry &application = applications.at(index);
        const QString description = application.comment.isEmpty() ? application.genericName : application.comment;
        m_menuItems.append(MenuItem::launcher(application.name, description, index, application.categories,
                                              application.keywords, applicationIcon(application.icon),
                                              application.id));
    }
}

} // namespace bqs::shell
