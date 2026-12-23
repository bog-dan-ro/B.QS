#pragma once

#include "wm/ShellSurface.hpp"

#include <QHash>
#include <QObject>
#include <QPointer>

#include <xcb/xcb.h>

class QWaylandCompositor;
class QWaylandSurface;

namespace bqs {

class Drag;
class DragTarget;
class Selection;
class SurfaceView;
class XDrag;
class XSelection;

namespace platform {
class XWaylandServer;
}

namespace wm {
class Window;
class WindowManager;
} // namespace wm

class XWaylandManager;

//! An X11 window, as the window manager sees it.
class XShellSurface final : public wm::ShellSurface
{
    Q_OBJECT

public:
    XShellSurface(XWaylandManager *manager, xcb_window_t window, QWaylandSurface *surface, QObject *parent = nullptr);

    xcb_window_t xWindow() const;

    QWaylandSurface *surface() const override;
    QString title() const override;
    QString applicationId() const override;
    QRect windowGeometry() const override;
    QSize minimumSize() const override;
    QSize maximumSize() const override;
    QWaylandSurface *parentSurface() const override;
    bool isModal() const override;
    bool isDecorated() const override;

    void configure(const QSize &size, bool active, bool maximized, bool fullscreen,
                   bool resizing) override;
    void setWindowPosition(const QPoint &position) override;
    void setMinimized(bool minimized) override;
    void requestClose() override;

    //! Called by the manager when X told it something changed.
    void updateTitle(const QString &title);
    void updateApplicationId(const QString &applicationId);
    void updateSizeHints(const QSize &minimum, const QSize &maximum);
    void updateTransientFor(xcb_window_t transientFor);
    void updateModal(bool modal);
    void updateDecorated(bool decorated);

private:
    XWaylandManager *m_manager = nullptr;
    xcb_window_t m_window = XCB_WINDOW_NONE;
    QPointer<QWaylandSurface> m_surface;
    QString m_title;
    QString m_applicationId;
    QSize m_minimumSize;
    QSize m_maximumSize;
    QPoint m_position;
    QSize m_configuredSize;
    xcb_window_t m_transientFor = XCB_WINDOW_NONE;
    bool m_active = false;
    bool m_modal = false;
    bool m_decorated = true;
};

/*!
 * The X window manager B.QS runs inside Xwayland.
 *
 * Xwayland turns X11 windows into Wayland surfaces but takes no window
 * management decisions: something has to redirect the X requests, tell clients
 * where they are, move keyboard focus and translate close requests. That is this
 * class. Everything it learns is handed to the ordinary window manager as an
 * XShellSurface, so an X11 window is stacked, focused, decorated and resized by
 * exactly the same code as a Wayland one.
 *
 * XWayland is a compatibility layer and is treated as one: it dictates nothing
 * about how native windows behave.
 */
class XWaylandManager : public QObject
{
    Q_OBJECT

public:
    XWaylandManager(QWaylandCompositor *compositor, wm::WindowManager *windowManager, Selection *clipboard,
                    Selection *primarySelection, platform::XWaylandServer *server, QObject *parent = nullptr);
    ~XWaylandManager() override;

    bool start();

    QWaylandSurface *surfaceForWindow(xcb_window_t window) const;

    //! What \a drag, from a Wayland client, has in \a surface; null if it takes no drops.
    DragTarget *enterDrag(Drag *drag, QWaylandSurface *surface);
    //! The drag of an X11 client is over \a surface, or none. Returns it if it is for that, and not X11, to take it.
    QWaylandSurface *moveX11Drag(QWaylandSurface *surface);
    void releaseX11Drag();

    //! X11 calls the shell surfaces need.
    void resizeWindow(xcb_window_t window, const QPoint &position, const QSize &size);
    void focusWindow(xcb_window_t window);
    void closeWindow(xcb_window_t window);
    void setMaximizedState(xcb_window_t window, bool maximized);
    void setMinimizedState(xcb_window_t window, bool minimized);

Q_SIGNALS:
    //! An X11 client has begun \a drag; cancel() it if it does not have the pointer.
    void dragRequested(Drag *drag);
    //! Where the pointer is, moveX11Drag() has another answer now.
    void x11DragChanged();

private:
    enum Atom {
        WmProtocols,
        WmDeleteWindow,
        WmTakeFocus,
        WmState,
        WmChangeState,
        WmNormalHints,
        WmName,
        WmClass,
        NetWmName,
        NetWmState,
        NetWmStateFullscreen,
        NetWmStateMaximizedHorizontal,
        NetWmStateMaximizedVertical,
        NetWmStateModal,
        NetSupported,
        NetSupportingWmCheck,
        NetActiveWindow,
        NetWmWindowType,
        NetWmWindowTypeNormal,
        NetWmWindowTypeDialog,
        NetWmWindowTypeUtility,
        NetWmWindowTypeToolbar,
        NetWmWindowTypeDock,
        NetWmWindowTypeMenu,
        NetWmWindowTypeDropdownMenu,
        NetWmWindowTypePopupMenu,
        NetWmWindowTypeTooltip,
        NetWmWindowTypeCombo,
        NetWmWindowTypeDnd,
        NetWmWindowTypeSplash,
        MotifWmHints,
        WlSurfaceId,
        WlSurfaceSerial,
        Utf8String,
        AtomCount,
    };

    struct XWindow
    {
        xcb_window_t window = XCB_WINDOW_NONE;
        QRect geometry;
        QString title;
        QString applicationId;
        QSize minimumSize;
        QSize maximumSize;
        xcb_window_t transientFor = XCB_WINDOW_NONE;
        quint32 pendingSurfaceId = 0;
        QPointer<QWaylandSurface> surface;
        QPointer<XShellSurface> shellSurface;
        QPointer<SurfaceView> unmanagedView;
        QPointer<wm::Window> managedWindow;
        bool overrideRedirect = false;
        //! The picture an X11 client drags along, right under the pointer.
        bool dragIcon = false;
        bool mapped = false;
        bool decorate = true;
        bool modal = false;
        bool positionSpecified = false;
        bool supportsDelete = false;
        bool supportsTakeFocus = false;
    };

    const XWindow *windowForSurface(const QWaylandSurface *surface) const;
    bool initializeAtoms();
    void announceWindowManager();
    void processEvents();
    void handleEvent(xcb_generic_event_t *event);

    void handleCreateNotify(xcb_create_notify_event_t *event);
    void handleDestroyNotify(xcb_destroy_notify_event_t *event);
    void handleMapRequest(xcb_map_request_event_t *event);
    void handleMapNotify(xcb_map_notify_event_t *event);
    void handleUnmapNotify(xcb_unmap_notify_event_t *event);
    void handleConfigureRequest(xcb_configure_request_event_t *event);
    void handleConfigureNotify(xcb_configure_notify_event_t *event);
    void handlePropertyNotify(xcb_property_notify_event_t *event);
    void handleClientMessage(xcb_client_message_event_t *event);

    void readTitle(XWindow *entry);
    void readApplicationId(XWindow *entry);
    void readSizeHints(XWindow *entry);
    void readProtocols(XWindow *entry);
    void readWindowType(XWindow *entry);
    void readTransientFor(XWindow *entry);
    void readWmState(XWindow *entry);
    void readMotifHints(XWindow *entry);
    void associate(XWindow *entry);
    void retryPendingAssociations();
    void present(XWindow *entry);
    void withdraw(XWindow *entry);
    void setWmState(xcb_window_t window, quint32 state);

    QWaylandCompositor *m_compositor = nullptr;
    wm::WindowManager *m_windowManager = nullptr;
    Selection *m_clipboard = nullptr;
    Selection *m_primarySelection = nullptr;
    platform::XWaylandServer *m_server = nullptr;
    QList<XSelection *> m_selections;
    XDrag *m_drag = nullptr;

    xcb_connection_t *m_connection = nullptr;
    xcb_screen_t *m_screen = nullptr;
    xcb_window_t m_root = XCB_WINDOW_NONE;
    xcb_window_t m_wmCheckWindow = XCB_WINDOW_NONE;
    xcb_atom_t m_atoms[AtomCount] = {};

    QHash<xcb_window_t, XWindow *> m_windows;
};

} // namespace bqs
