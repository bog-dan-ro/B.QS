#include "shell/Shell.hpp"

#include "decorations/BeLook.hpp"
#include "shell/Deskbar.hpp"
#include "shell/MenuView.hpp"
#include "shell/Session.hpp"
#include "shell/ShellWidget.hpp"
#include "wm/Window.hpp"
#include "wm/WindowManager.hpp"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QMouseEvent>

namespace bqs::shell {
namespace {

//! Menu item ids at or above zero index into the session's application list.
constexpr int kQuitItemId = -2;

} // namespace

Shell::Shell(wm::WindowManager *windowManager, const QString &waylandSocket, QObject *parent)
    : QObject(parent), m_windowManager(windowManager)
{
    m_session = new Session(waylandSocket, this);

    m_deskbar = new Deskbar;
    m_menu = new MenuView;
    m_menu->hide();

    connect(m_deskbar, &ShellWidget::damaged, this, [this] { addDamage(QRegion(m_deskbarGeometry)); });
    connect(m_menu, &ShellWidget::damaged, this, [this] {
        if (m_menuVisible)
            addDamage(QRegion(m_menuGeometry));
    });
    connect(m_deskbar, &Deskbar::logoClicked, this, [this] {
        if (m_menuVisible) {
            closeMenu();
            return;
        }
        // The reference opens the Be menu beside the Deskbar, not over it.
        openMenu(m_deskbarGeometry.topLeft(), MenuCorner::TopRight);
    });
    connect(m_deskbar, &Deskbar::entryActivated, this, [this](int index) {
        const QList<wm::Window *> &windows = m_windowManager->windowsInCreationOrder();
        if (index >= 0 && index < windows.size())
            m_windowManager->activate(windows.at(index));
    });
    connect(m_menu, &MenuView::triggered, this, &Shell::activateMenuItem);
    connect(m_menu, &MenuView::dismissed, this, &Shell::closeMenu);
    connect(m_windowManager, &wm::WindowManager::windowListChanged, this, &Shell::syncWindowList);

    syncWindowList();
}

void Shell::setOutputSize(const QSize &size)
{
    if (m_outputSize == size)
        return;

    m_outputSize = size;
    relayout();
}

QColor Shell::desktopColor() const
{
    return look::desktop();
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
    return result;
}

bool Shell::handlePointerPress(const QPoint &position, Qt::MouseButton button)
{
    QPoint local;
    ShellWidget *layer = layerAt(position, &local);

    if (m_menuVisible && layer != m_menu) {
        // A click that dismisses a menu is swallowed, so it cannot also land in
        // whatever the menu was covering.
        closeMenu();
        return true;
    }

    if (!layer)
        return false;

    m_pointerLayer = layer;
    QWidget *child = layer->childAt(local);
    m_pointerTarget = child ? child : static_cast<QWidget *>(layer);
    deliverMouse(m_pointerTarget, QEvent::MouseButtonPress, m_pointerTarget->mapFrom(layer, local), position,
                 button, button);
    return true;
}

bool Shell::handlePointerMove(const QPoint &position)
{
    QPoint local;
    ShellWidget *layer = layerAt(position, &local);
    setHoverLayer(layer);

    // An open menu takes over a drag as soon as the pointer enters it, so the
    // BeOS press-drag-release gesture picks an item.
    if (m_menuVisible && layer == m_menu) {
        deliverMouse(m_menu, QEvent::MouseMove, local, position, Qt::NoButton, Qt::LeftButton);
        return true;
    }

    if (m_pointerTarget && m_pointerLayer) {
        QPoint layerLocal = position - (m_pointerLayer == m_menu ? m_menuGeometry : m_deskbarGeometry).topLeft();
        deliverMouse(m_pointerTarget, QEvent::MouseMove, m_pointerTarget->mapFrom(m_pointerLayer, layerLocal),
                     position, Qt::NoButton, Qt::LeftButton);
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
    // A menu is opened by the release, never by the press: a menu that appeared
    // under the pointer on press would be dismissed by its own release.
    if (m_desktopMenuPending) {
        m_desktopMenuPending = false;
        if (button == Qt::RightButton) {
            openMenu(position, MenuCorner::TopLeft);
            return true;
        }
    }

    QPoint local;
    ShellWidget *layer = layerAt(position, &local);

    if (m_menuVisible && layer == m_menu) {
        m_pointerTarget = nullptr;
        m_pointerLayer = nullptr;
        deliverMouse(m_menu, QEvent::MouseButtonRelease, local, position, button, Qt::NoButton);
        return true;
    }

    if (!m_pointerTarget || !m_pointerLayer)
        return layer != nullptr;

    QWidget *target = m_pointerTarget;
    ShellWidget *pointerLayer = m_pointerLayer;
    m_pointerTarget = nullptr;
    m_pointerLayer = nullptr;

    const QRect layerGeometry = pointerLayer == m_menu ? m_menuGeometry : m_deskbarGeometry;
    deliverMouse(target, QEvent::MouseButtonRelease, target->mapFrom(pointerLayer, position - layerGeometry.topLeft()),
                 position, button, Qt::NoButton);
    return true;
}

bool Shell::handleDesktopPress(const QPoint &position, Qt::MouseButton button)
{
    Q_UNUSED(position);

    if (m_menuVisible) {
        closeMenu();
        return true;
    }

    if (button != Qt::RightButton)
        return false;

    m_desktopMenuPending = true;
    return true;
}

bool Shell::handleKeyPress(QKeyEvent *event)
{
    if (!m_menuVisible)
        return false;

    return m_menu->handleKey(event->key());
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

void Shell::relayout()
{
    if (m_outputSize.isEmpty())
        return;

    const QRect previousDeskbar = m_deskbarGeometry;
    const QSize preferred = m_deskbar->preferredSize();
    const int height = qMin(preferred.height(), m_outputSize.height());
    m_deskbarGeometry = QRect(m_outputSize.width() - preferred.width(), 0, preferred.width(), height);
    m_deskbar->resize(m_deskbarGeometry.size());
    if (previousDeskbar != m_deskbarGeometry)
        m_damage |= QRegion(previousDeskbar) | QRegion(m_deskbarGeometry);

    // The Deskbar floats above the window stack, so a zoomed window stops at its
    // edge instead of disappearing underneath it.
    m_windowManager->setAvailableFrameRect(
        QRect(0, 0, m_outputSize.width() - m_deskbarGeometry.width(), m_outputSize.height()));

    if (m_menuVisible)
        openMenu(m_menuAnchor, m_menuCorner);

    emit damaged();
}

void Shell::syncWindowList()
{
    QList<Deskbar::Entry> entries;
    for (wm::Window *window : m_windowManager->windowsInCreationOrder()) {
        const QString title = window->title();
        entries.append({ title.isEmpty() ? QStringLiteral("Untitled") : title,
                         window == m_windowManager->activeWindow() });
    }

    m_deskbar->setEntries(entries);
    relayout();
}

void Shell::openMenu(const QPoint &anchor, MenuCorner corner)
{
    QList<MenuItem> items;
    const QList<Session::Application> &applications = m_session->applications();
    for (int index = 0; index < applications.size(); ++index)
        items.append(MenuItem::action(applications.at(index).label, index));
    if (!applications.isEmpty())
        items.append(MenuItem::divider());
    items.append(MenuItem::action(QStringLiteral("Quit B.QS"), kQuitItemId));

    m_menu->setItems(items);
    const QSize size = m_menu->preferredSize();
    m_menu->resize(size);

    QPoint topLeft = anchor;
    if (corner == MenuCorner::TopRight || topLeft.x() + size.width() > m_outputSize.width())
        topLeft.setX(anchor.x() - size.width());
    topLeft.setX(qBound(0, topLeft.x(), qMax(0, m_outputSize.width() - size.width())));
    topLeft.setY(qBound(0, topLeft.y(), qMax(0, m_outputSize.height() - size.height())));

    m_menuAnchor = anchor;
    m_menuCorner = corner;
    m_damage |= QRegion(m_menuGeometry);
    m_menuGeometry = QRect(topLeft, size);
    m_damage |= QRegion(m_menuGeometry);
    m_menuVisible = true;
    m_menu->clearHighlight();
    m_deskbar->setMenuOpen(true);
    emit damaged();
}

void Shell::closeMenu()
{
    if (!m_menuVisible)
        return;

    m_menuVisible = false;
    m_desktopMenuPending = false;
    m_damage |= QRegion(m_menuGeometry);
    m_menu->clearHighlight();
    m_deskbar->setMenuOpen(false);
    if (m_pointerLayer == m_menu) {
        m_pointerLayer = nullptr;
        m_pointerTarget = nullptr;
    }
    if (m_hoverLayer == m_menu)
        m_hoverLayer = nullptr;
    emit damaged();
}

void Shell::activateMenuItem(int id)
{
    closeMenu();

    if (id == kQuitItemId) {
        emit quitRequested();
        return;
    }

    const QList<Session::Application> &applications = m_session->applications();
    if (id >= 0 && id < applications.size())
        m_session->launch(applications.at(id));
}

ShellWidget *Shell::layerAt(const QPoint &position, QPoint *layerLocal) const
{
    const QList<Layer> stack = layers();
    for (auto it = stack.crbegin(); it != stack.crend(); ++it) {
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
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(m_hoverLayer, &leave);
    }
    m_hoverLayer = layer;
    if (m_hoverLayer) {
        QEvent enter(QEvent::Enter);
        QCoreApplication::sendEvent(m_hoverLayer, &enter);
    }
}

} // namespace bqs::shell
