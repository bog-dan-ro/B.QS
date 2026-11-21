#include "shell/MenuView.hpp"

#include "shell/menu/LauncherView.hpp"
#include "shell/menu/PopupMenuView.hpp"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QStackedLayout>

namespace bqs::shell {

MenuView::MenuView(QWidget *parent) : ShellWidget(parent)
{
    setObjectName(QStringLiteral("menuView"));
    setMouseTracking(true);

    QFont menuFont = font();
    if (menuFont.pointSize() < 11)
        menuFont.setPointSize(11);
    setFont(menuFont);

    m_stackLayout = new QStackedLayout(this);
    m_stackLayout->setSizeConstraint(QLayout::SetNoConstraint);
    m_stackLayout->setContentsMargins(0, 0, 0, 0);
    m_stackLayout->setSpacing(0);

    m_popupView = new PopupMenuView(this);
    m_launcherView = new LauncherView(this);

    m_stackLayout->addWidget(m_popupView);
    m_stackLayout->addWidget(m_launcherView);
    m_stackLayout->setCurrentWidget(m_popupView);

    connect(m_popupView, &PopupMenuView::triggered, this, &MenuView::triggered);
    connect(m_popupView, &PopupMenuView::dismissed, this, &MenuView::dismissed);
    connect(m_popupView, &PopupMenuView::needsUpdate, this, &MenuView::invalidate);

    connect(m_launcherView, &LauncherView::triggered, this, &MenuView::triggered);
    connect(m_launcherView, &LauncherView::dismissed, this, &MenuView::dismissed);
    connect(m_launcherView, &LauncherView::needsUpdate, this, &MenuView::invalidate);
    connect(m_launcherView, &LauncherView::contextMenuRequested, this, [this](int id, const QPoint &position) {
        emit launcherContextMenuRequested(id, m_launcherView->mapTo(this, position));
    });
}

void MenuView::setItems(const QList<MenuItem> &items)
{
    m_mode = Mode::Popup;
    m_stackLayout->setCurrentWidget(m_popupView);
    m_popupView->setItems(items);
    invalidate();
}

void MenuView::setLauncherItems(const QList<MenuItem> &items)
{
    m_mode = Mode::Launcher;
    m_stackLayout->setCurrentWidget(m_launcherView);
    m_launcherView->setItems(items);
    invalidate();
}

void MenuView::setMenuCategories(const QList<DesktopMenuCategory> &categories)
{
    m_launcherView->setMenuCategories(categories);
}

QSize MenuView::preferredSize() const
{
    if (m_mode == Mode::Launcher)
        return m_launcherView->preferredSize();
    return m_popupView->preferredSize();
}

void MenuView::clearHighlight()
{
    if (m_mode == Mode::Popup) {
        m_popupView->clearHighlight();
        invalidate();
    } else {
        m_launcherView->clearHighlight();
    }
}

void MenuView::resetLauncherSearch()
{
    m_launcherView->resetSearch();
}

bool MenuView::handleKey(QKeyEvent *event)
{
    bool handled = false;
    if (m_mode == Mode::Popup)
        handled = m_popupView->handleKey(event);
    else
        handled = m_launcherView->handleKey(event);

    if (handled)
        invalidate();
    return handled;
}

bool MenuView::scroll(int angleDelta, const QPoint &localPos)
{
    if (m_mode == Mode::Popup) {
        const bool handled = m_popupView->scroll(angleDelta, m_popupView->mapFrom(this, localPos));
        if (handled)
            invalidate();
        return handled;
    }
    if (m_mode == Mode::Launcher) {
        bool handled = m_launcherView->scroll(angleDelta, localPos);
        if (handled)
            invalidate();
        return handled;
    }
    return false;
}

void MenuView::mousePressEvent(QMouseEvent *event)
{
    event->accept();
    if (m_inMouseEvent)
        return;
    m_inMouseEvent = true;

    const QPoint pos = event->position().toPoint();
    if (m_mode == Mode::Popup && m_popupView) {
        m_popupView->handleMouseMove(m_popupView->mapFrom(this, pos));
    } else if (m_mode == Mode::Launcher && m_launcherView) {
        m_launcherView->handleMouseMove(m_launcherView->mapFrom(this, pos));
    }

    m_inMouseEvent = false;
}

void MenuView::mouseMoveEvent(QMouseEvent *event)
{
    event->accept();
    if (m_inMouseEvent)
        return;
    m_inMouseEvent = true;

    const QPoint pos = event->position().toPoint();
    if (m_mode == Mode::Popup && m_popupView) {
        m_popupView->handleMouseMove(m_popupView->mapFrom(this, pos));
    } else if (m_mode == Mode::Launcher && m_launcherView) {
        m_launcherView->handleMouseMove(m_launcherView->mapFrom(this, pos));
    }

    m_inMouseEvent = false;
}

void MenuView::mouseReleaseEvent(QMouseEvent *event)
{
    event->accept();
    if (m_inMouseEvent)
        return;
    m_inMouseEvent = true;

    const QPoint pos = event->position().toPoint();
    if (m_mode == Mode::Popup && m_popupView) {
        m_popupView->handleMouseRelease(m_popupView->mapFrom(this, pos));
    } else if (m_mode == Mode::Launcher && m_launcherView) {
        m_launcherView->handleMouseRelease(m_launcherView->mapFrom(this, pos));
    }

    m_inMouseEvent = false;
}

void MenuView::leaveEvent(QEvent *event)
{
    event->accept();
    clearHighlight();
}

} // namespace bqs::shell
