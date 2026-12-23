#include "compositor/XWaylandManager.hpp"

#include "compositor/SurfaceView.hpp"
#include "compositor/Drag.hpp"
#include "compositor/XDrag.hpp"
#include "compositor/XSelection.hpp"
#include "platform/XWaylandServer.hpp"
#include "wm/Window.hpp"
#include "wm/WindowManager.hpp"

#include <QDebug>
#include <QSocketNotifier>
#include <QWaylandClient>
#include <QWaylandCompositor>
#include <QWaylandSeat>
#include <QWaylandSurface>

#include <wayland-server-core.h>

#include <xcb/composite.h>
#include <xcb/xcb_icccm.h>

namespace bqs {
namespace {

constexpr const char *kAtomNames[] = {
    "WM_PROTOCOLS",
    "WM_DELETE_WINDOW",
    "WM_TAKE_FOCUS",
    "WM_STATE",
    "WM_CHANGE_STATE",
    "WM_NORMAL_HINTS",
    "WM_NAME",
    "WM_CLASS",
    "_NET_WM_NAME",
    "_NET_WM_STATE",
    "_NET_WM_STATE_FULLSCREEN",
    "_NET_WM_STATE_MAXIMIZED_HORZ",
    "_NET_WM_STATE_MAXIMIZED_VERT",
    "_NET_WM_STATE_MODAL",
    "_NET_SUPPORTED",
    "_NET_SUPPORTING_WM_CHECK",
    "_NET_ACTIVE_WINDOW",
    "_NET_WM_WINDOW_TYPE",
    "_NET_WM_WINDOW_TYPE_NORMAL",
    "_NET_WM_WINDOW_TYPE_DIALOG",
    "_NET_WM_WINDOW_TYPE_UTILITY",
    "_NET_WM_WINDOW_TYPE_TOOLBAR",
    "_NET_WM_WINDOW_TYPE_DOCK",
    "_NET_WM_WINDOW_TYPE_MENU",
    "_NET_WM_WINDOW_TYPE_DROPDOWN_MENU",
    "_NET_WM_WINDOW_TYPE_POPUP_MENU",
    "_NET_WM_WINDOW_TYPE_TOOLTIP",
    "_NET_WM_WINDOW_TYPE_COMBO",
    "_NET_WM_WINDOW_TYPE_DND",
    "_NET_WM_WINDOW_TYPE_SPLASH",
    "_MOTIF_WM_HINTS",
    "WL_SURFACE_ID",
    "WL_SURFACE_SERIAL",
    "UTF8_STRING",
};

struct MwmHints {
    quint32 flags;
    quint32 functions;
    quint32 decorations;
    qint32 input_mode;
    quint32 status;
};
constexpr quint32 kMwmHintsDecorations = (1 << 1);
bool debugEnabled()
{
    static const bool enabled = qEnvironmentVariableIsSet("BQS_XWM_DEBUG");
    return enabled;
}

constexpr quint32 kWithdrawnState = 0;
constexpr quint32 kNormalState = 1;
constexpr quint32 kIconicState = 3;

//! _NET_WM_STATE actions.
constexpr quint32 kStateRemove = 0;
constexpr quint32 kStateAdd = 1;
constexpr quint32 kStateToggle = 2;

} // namespace

XShellSurface::XShellSurface(XWaylandManager *manager, xcb_window_t window, QWaylandSurface *surface, QObject *parent)
    : wm::ShellSurface(parent), m_manager(manager), m_window(window), m_surface(surface)
{
}

xcb_window_t XShellSurface::xWindow() const
{
    return m_window;
}

QWaylandSurface *XShellSurface::surface() const
{
    return m_surface;
}

QString XShellSurface::title() const
{
    return m_title;
}

QString XShellSurface::applicationId() const
{
    return m_applicationId;
}

QRect XShellSurface::windowGeometry() const
{
    // An X11 surface is exactly its window: Xwayland commits no slack around it.
    return QRect(QPoint(0, 0), m_surface ? m_surface->destinationSize() : QSize());
}

QSize XShellSurface::minimumSize() const
{
    return m_minimumSize;
}

QSize XShellSurface::maximumSize() const
{
    return m_maximumSize;
}

QWaylandSurface *XShellSurface::parentSurface() const
{
    if (m_transientFor != XCB_WINDOW_NONE)
        return m_manager->surfaceForWindow(m_transientFor);
    return nullptr;
}

bool XShellSurface::isModal() const
{
    return m_modal;
}

bool XShellSurface::isDecorated() const
{
    return m_decorated;
}

void XShellSurface::updateTransientFor(xcb_window_t transientFor)
{
    if (m_transientFor == transientFor)
        return;
    m_transientFor = transientFor;
    emit parentSurfaceChanged();
}

void XShellSurface::updateModal(bool modal)
{
    if (m_modal == modal)
        return;
    m_modal = modal;
    emit modalChanged();
}

void XShellSurface::updateDecorated(bool decorated)
{
    if (m_decorated == decorated)
        return;
    m_decorated = decorated;
    emit decorationChanged();
}

void XShellSurface::configure(const QSize &size, bool active, bool maximized, bool fullscreen,
                              bool resizing)
{
    Q_UNUSED(resizing);
    // An X client learns its state from _NET_WM_STATE, which XWaylandManager
    // does not set yet, so nothing here asks a fullscreen X window to redraw.
    Q_UNUSED(fullscreen);

    if (size != m_configuredSize) {
        m_configuredSize = size;
        m_manager->resizeWindow(m_window, m_position, size);
        m_manager->setMaximizedState(m_window, maximized);
    }

    if (active != m_active) {
        m_active = active;
        if (active)
            m_manager->focusWindow(m_window);
    }
}

void XShellSurface::setWindowPosition(const QPoint &position)
{
    if (m_position == position)
        return;

    // Unlike a Wayland client, an X11 client is entitled to know where it is.
    m_position = position;
    if (!m_configuredSize.isEmpty())
        m_manager->resizeWindow(m_window, m_position, m_configuredSize);
}

void XShellSurface::setMinimized(bool minimized)
{
    m_manager->setMinimizedState(m_window, minimized);
}

void XShellSurface::requestClose()
{
    m_manager->closeWindow(m_window);
}

void XShellSurface::updateTitle(const QString &title)
{
    if (m_title == title)
        return;

    m_title = title;
    emit titleChanged();
}

void XShellSurface::updateApplicationId(const QString &applicationId)
{
    if (m_applicationId == applicationId)
        return;
    m_applicationId = applicationId;
    emit applicationIdChanged();
}

void XShellSurface::updateSizeHints(const QSize &minimum, const QSize &maximum)
{
    m_minimumSize = minimum;
    m_maximumSize = maximum;
}

XWaylandManager::XWaylandManager(QWaylandCompositor *compositor, wm::WindowManager *windowManager,
                                 Selection *clipboard, Selection *primarySelection, platform::XWaylandServer *server,
                                 QObject *parent)
    : QObject(parent), m_compositor(compositor), m_windowManager(windowManager), m_clipboard(clipboard),
      m_primarySelection(primarySelection), m_server(server)
{
}

XWaylandManager::~XWaylandManager()
{
    qDeleteAll(m_selections);
    delete m_drag;
    qDeleteAll(m_windows);
    m_windows.clear();
    if (m_connection)
        xcb_disconnect(m_connection);
}

bool XWaylandManager::start()
{
    m_connection = xcb_connect_to_fd(m_server->windowManagerFd(), nullptr);
    if (xcb_connection_has_error(m_connection)) {
        qWarning() << "B.QS could not connect to Xwayland as its window manager";
        xcb_disconnect(m_connection);
        m_connection = nullptr;
        return false;
    }

    const xcb_setup_t *setup = xcb_get_setup(m_connection);
    xcb_screen_iterator_t screens = xcb_setup_roots_iterator(setup);
    m_screen = screens.data;
    m_root = m_screen->root;

    if (!initializeAtoms())
        return false;

    const quint32 rootEvents =
            XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY | XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_PROPERTY_CHANGE;
    if (xcb_generic_error_t *error = xcb_request_check(
                m_connection,
                xcb_change_window_attributes_checked(m_connection, m_root, XCB_CW_EVENT_MASK, &rootEvents))) {
        // Substructure redirect is exclusive: without it B.QS is not the window
        // manager and would silently manage nothing.
        qWarning() << "B.QS could not become the X window manager; X error" << error->error_code;
        free(error);
        return false;
    }
    /*
     * Rootless Xwayland only creates a Wayland surface for an X window that is
     * manually composite-redirected: the redirect is what tells it the window
     * manager, rather than the X server, owns presentation. Without this it
     * serves X clients happily and produces no surfaces at all.
     */
    xcb_composite_redirect_subwindows(m_connection, m_root, XCB_COMPOSITE_REDIRECT_MANUAL);

    announceWindowManager();
    const auto x11HasKeyboard = [this] {
        const QWaylandSurface *focus = m_compositor->defaultSeat()->keyboardFocus();
        return focus && focus->waylandClient() == m_server->client();
    };
    m_selections = {new XSelection(m_connection, m_screen, "CLIPBOARD", m_clipboard, x11HasKeyboard, this),
                    new XSelection(m_connection, m_screen, "PRIMARY", m_primarySelection, x11HasKeyboard, this)};
    m_drag = new XDrag(m_connection, m_screen, m_server->client(), this);
    connect(m_drag, &XDrag::dragRequested, this, &XWaylandManager::dragRequested);
    connect(m_drag, &XDrag::changed, this, &XWaylandManager::x11DragChanged);
    xcb_flush(m_connection);

    auto *notifier = new QSocketNotifier(xcb_get_file_descriptor(m_connection), QSocketNotifier::Read, this);
    connect(notifier, &QSocketNotifier::activated, this, &XWaylandManager::processEvents);
    // Events may already be queued inside xcb from the atom round trip, and the
    // socket would then never become readable again to announce them.
    processEvents();

    // A surface may reach us after the X window that owns it has announced its
    // id, so every new surface is a chance to complete an association.
    connect(m_compositor, &QWaylandCompositor::surfaceCreated, this, [this](QWaylandSurface *surface) {
        if (debugEnabled()) {
            qInfo() << "XWM sees a new surface" << surface << "from xwayland:"
                    << (surface && surface->client() && surface->client()->client() == m_server->client());
        }
        retryPendingAssociations();
    });

    qInfo() << "B.QS is managing X11 windows on" << qPrintable(m_server->display());
    return true;
}

QWaylandSurface *XWaylandManager::surfaceForWindow(xcb_window_t window) const
{
    XWindow *entry = m_windows.value(window);
    return entry ? entry->surface.data() : nullptr;
}

const XWaylandManager::XWindow *XWaylandManager::windowForSurface(const QWaylandSurface *surface) const
{
    for (const XWindow *entry : m_windows) {
        if (surface && entry->surface == surface)
            return entry;
    }
    return nullptr;
}

DragTarget *XWaylandManager::enterDrag(Drag *drag, QWaylandSurface *surface)
{
    const XWindow *entry = windowForSurface(surface);
    return entry ? m_drag->enter(drag->source(), entry->window, entry->geometry.topLeft()) : nullptr;
}

QWaylandSurface *XWaylandManager::moveX11Drag(QWaylandSurface *surface)
{
    const XWindow *entry = windowForSurface(surface);
    return m_drag->move(entry ? entry->window : xcb_window_t(XCB_WINDOW_NONE)) ? surface : nullptr;
}

void XWaylandManager::releaseX11Drag()
{
    m_drag->release();
}

bool XWaylandManager::initializeAtoms()
{
    xcb_intern_atom_cookie_t cookies[AtomCount];
    for (int index = 0; index < AtomCount; ++index) {
        const char *name = kAtomNames[index];
        cookies[index] = xcb_intern_atom(m_connection, 0, quint16(qstrlen(name)), name);
    }

    for (int index = 0; index < AtomCount; ++index) {
        xcb_generic_error_t *error = nullptr;
        xcb_intern_atom_reply_t *reply = xcb_intern_atom_reply(m_connection, cookies[index], &error);
        if (!reply) {
            free(error);
            qWarning() << "B.QS could not intern the X atom" << kAtomNames[index];
            return false;
        }
        m_atoms[index] = reply->atom;
        free(reply);
    }
    return true;
}

void XWaylandManager::announceWindowManager()
{
    // An X11 application checks for these before believing a window manager is
    // running, and some behave badly when they find none.
    m_wmCheckWindow = xcb_generate_id(m_connection);
    xcb_create_window(m_connection, XCB_COPY_FROM_PARENT, m_wmCheckWindow, m_root, 0, 0, 1, 1, 0,
                      XCB_WINDOW_CLASS_INPUT_OUTPUT, m_screen->root_visual, 0, nullptr);

    const char *name = "B.QS";
    xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, m_wmCheckWindow, m_atoms[NetWmName], m_atoms[Utf8String],
                        8, quint32(qstrlen(name)), name);
    xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, m_wmCheckWindow, m_atoms[NetSupportingWmCheck],
                        XCB_ATOM_WINDOW, 32, 1, &m_wmCheckWindow);
    xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, m_root, m_atoms[NetSupportingWmCheck], XCB_ATOM_WINDOW, 32,
                        1, &m_wmCheckWindow);

    const xcb_atom_t supported[] = {
        m_atoms[NetWmName],
        m_atoms[NetWmState],
        m_atoms[NetWmStateMaximizedHorizontal],
        m_atoms[NetWmStateMaximizedVertical],
        m_atoms[NetWmStateModal],
        m_atoms[NetActiveWindow],
        m_atoms[NetWmWindowType],
    };
    xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, m_root, m_atoms[NetSupported], XCB_ATOM_ATOM, 32,
                        quint32(std::size(supported)), supported);
}

void XWaylandManager::processEvents()
{
    while (xcb_generic_event_t *event = xcb_poll_for_event(m_connection)) {
        handleEvent(event);
        free(event);
    }
    xcb_flush(m_connection);
}

void XWaylandManager::handleEvent(xcb_generic_event_t *event)
{
    if (debugEnabled())
        qInfo() << "XWM event" << (event->response_type & 0x7F);

    for (XSelection *selection : std::as_const(m_selections))
        selection->handleEvent(event);
    m_drag->handleEvent(event);

    switch (event->response_type & 0x7F) {
    case 0: {
        const auto *error = reinterpret_cast<xcb_generic_error_t *>(event);
        qWarning() << "XWM X error" << error->error_code << "for request" << error->major_code << "."
                   << error->minor_code;
        break;
    }
    case XCB_CREATE_NOTIFY:
        handleCreateNotify(reinterpret_cast<xcb_create_notify_event_t *>(event));
        break;
    case XCB_DESTROY_NOTIFY:
        handleDestroyNotify(reinterpret_cast<xcb_destroy_notify_event_t *>(event));
        break;
    case XCB_MAP_REQUEST:
        handleMapRequest(reinterpret_cast<xcb_map_request_event_t *>(event));
        break;
    case XCB_MAP_NOTIFY:
        handleMapNotify(reinterpret_cast<xcb_map_notify_event_t *>(event));
        break;
    case XCB_UNMAP_NOTIFY:
        handleUnmapNotify(reinterpret_cast<xcb_unmap_notify_event_t *>(event));
        break;
    case XCB_CONFIGURE_REQUEST:
        handleConfigureRequest(reinterpret_cast<xcb_configure_request_event_t *>(event));
        break;
    case XCB_CONFIGURE_NOTIFY:
        handleConfigureNotify(reinterpret_cast<xcb_configure_notify_event_t *>(event));
        break;
    case XCB_PROPERTY_NOTIFY:
        handlePropertyNotify(reinterpret_cast<xcb_property_notify_event_t *>(event));
        break;
    case XCB_CLIENT_MESSAGE:
        handleClientMessage(reinterpret_cast<xcb_client_message_event_t *>(event));
        break;
    default:
        break;
    }
}

void XWaylandManager::handleCreateNotify(xcb_create_notify_event_t *event)
{
    // B.QS's own have nothing to manage: this one, and the selections'.
    const xcb_setup_t *setup = xcb_get_setup(m_connection);
    if ((event->window & ~setup->resource_id_mask) == setup->resource_id_base)
        return;

    auto *entry = new XWindow;
    entry->window = event->window;
    entry->geometry = QRect(event->x, event->y, event->width, event->height);
    entry->overrideRedirect = event->override_redirect;
    m_windows.insert(event->window, entry);

    const quint32 events = XCB_EVENT_MASK_PROPERTY_CHANGE;
    xcb_change_window_attributes(m_connection, event->window, XCB_CW_EVENT_MASK, &events);

    readTitle(entry);
    readApplicationId(entry);
    readSizeHints(entry);
    readProtocols(entry);
    readWindowType(entry);
    readTransientFor(entry);
    readWmState(entry);
    readMotifHints(entry);
}

void XWaylandManager::handleDestroyNotify(xcb_destroy_notify_event_t *event)
{
    XWindow *entry = m_windows.take(event->window);
    if (!entry)
        return;

    withdraw(entry);
    delete entry;
}

void XWaylandManager::handleMapRequest(xcb_map_request_event_t *event)
{
    XWindow *entry = m_windows.value(event->window);
    if (!entry)
        return;

    /*
     * Drop the X border. Xwayland's surface for a redirected window covers the
     * border as well, so a window with one commits a surface two pixels larger
     * than itself, the window manager configures it to that size, and the two
     * chase each other. B.QS draws the frame anyway.
     */
    const quint32 noBorder = 0;
    xcb_configure_window(m_connection, event->window, XCB_CONFIG_WINDOW_BORDER_WIDTH, &noBorder);

    // B.QS does not deny maps; the window manager decides where it goes, not
    // whether it exists.
    setWmState(event->window, kNormalState);
    xcb_map_window(m_connection, event->window);
}

void XWaylandManager::handleMapNotify(xcb_map_notify_event_t *event)
{
    XWindow *entry = m_windows.value(event->window);
    if (!entry)
        return;

    entry->mapped = true;
    present(entry);
}

void XWaylandManager::handleUnmapNotify(xcb_unmap_notify_event_t *event)
{
    XWindow *entry = m_windows.value(event->window);
    if (!entry)
        return;

    entry->mapped = false;
    setWmState(event->window, kWithdrawnState);
    withdraw(entry);
}

void XWaylandManager::handleConfigureRequest(xcb_configure_request_event_t *event)
{
    XWindow *entry = m_windows.value(event->window);
    if (!entry)
        return;

    /*
     * An X11 client is allowed to resize itself. The request is honoured, and
     * the new surface size then reaches the window manager the same way a
     * Wayland client's does - through the commit.
     */
    if (debugEnabled()) {
        qInfo() << "XWM configure request" << Qt::hex << event->window << Qt::dec << event->width << "x"
                << event->height << "mask" << event->value_mask;
    }

    quint16 mask = 0;
    quint32 values[4] = {};
    int count = 0;
    if (event->value_mask & XCB_CONFIG_WINDOW_X) {
        mask |= XCB_CONFIG_WINDOW_X;
        values[count++] = event->x;
        entry->geometry.setX(event->x);
    }
    if (event->value_mask & XCB_CONFIG_WINDOW_Y) {
        mask |= XCB_CONFIG_WINDOW_Y;
        values[count++] = event->y;
        entry->geometry.setY(event->y);
    }
    if (event->value_mask & XCB_CONFIG_WINDOW_WIDTH) {
        mask |= XCB_CONFIG_WINDOW_WIDTH;
        values[count++] = event->width;
        entry->geometry.setWidth(event->width);
    }
    if (event->value_mask & XCB_CONFIG_WINDOW_HEIGHT) {
        mask |= XCB_CONFIG_WINDOW_HEIGHT;
        values[count++] = event->height;
        entry->geometry.setHeight(event->height);
    }
    if (count > 0)
        xcb_configure_window(m_connection, event->window, mask, values);

    if (entry->managedWindow) {
        if ((event->value_mask & (XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y))
            && (!entry->decorate || entry->positionSpecified)) {
            entry->managedWindow->setPosition(entry->geometry.topLeft());
            entry->managedWindow->markPlaced();
        }
        if (event->value_mask & (XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT))
            entry->managedWindow->setTargetSize(entry->geometry.size());
    }
}

void XWaylandManager::handleConfigureNotify(xcb_configure_notify_event_t *event)
{
    XWindow *entry = m_windows.value(event->window);
    if (!entry)
        return;

    if (debugEnabled()) {
        qInfo() << "XWM configure notify" << Qt::hex << event->window << Qt::dec << event->width << "x" << event->height
                << "at" << event->x << event->y;
    }

    entry->geometry = QRect(event->x, event->y, event->width, event->height);
    if (entry->unmanagedView)
        m_windowManager->setUnmanagedPosition(entry->unmanagedView, entry->geometry.topLeft());
}

void XWaylandManager::handlePropertyNotify(xcb_property_notify_event_t *event)
{
    XWindow *entry = m_windows.value(event->window);
    if (!entry)
        return;

    if (event->atom == m_atoms[NetWmName] || event->atom == m_atoms[WmName])
        readTitle(entry);
    else if (event->atom == m_atoms[WmClass])
        readApplicationId(entry);
    else if (event->atom == m_atoms[WmNormalHints])
        readSizeHints(entry);
    else if (event->atom == m_atoms[WmProtocols])
        readProtocols(entry);
    else if (event->atom == m_atoms[NetWmWindowType])
        readWindowType(entry);
    else if (event->atom == XCB_ATOM_WM_TRANSIENT_FOR)
        readTransientFor(entry);
    else if (event->atom == m_atoms[NetWmState])
        readWmState(entry);
    else if (event->atom == m_atoms[MotifWmHints])
        readMotifHints(entry);
}

void XWaylandManager::handleClientMessage(xcb_client_message_event_t *event)
{
    if (event->type == m_atoms[WlSurfaceId] || event->type == m_atoms[WlSurfaceSerial]) {
        XWindow *entry = m_windows.value(event->window);
        if (debugEnabled()) {
            qInfo() << "XWM surface id" << event->data.data32[0] << "for window" << Qt::hex << event->window
                    << "known:" << (entry != nullptr);
        }
        if (!entry)
            return;

        entry->pendingSurfaceId = event->data.data32[0];
        associate(entry);
        return;
    }

    if (event->type == m_atoms[WmChangeState] && event->data.data32[0] == kIconicState) {
        XWindow *entry = m_windows.value(event->window);
        if (entry && entry->managedWindow)
            m_windowManager->setMinimized(entry->managedWindow, true);
        return;
    }

    if (event->type == m_atoms[NetActiveWindow]) {
        XWindow *entry = m_windows.value(event->window);
        if (entry && entry->managedWindow)
            m_windowManager->activate(entry->managedWindow);
        return;
    }

    if (event->type == m_atoms[NetWmState]) {
        XWindow *entry = m_windows.value(event->window);
        if (!entry)
            return;

        const quint32 action = event->data.data32[0];
        for (int index = 1; index <= 2; ++index) {
            const xcb_atom_t state = event->data.data32[index];
            if (state == m_atoms[NetWmStateModal]) {
                const bool modal = action == kStateAdd || (action == kStateToggle && !entry->modal);
                if (action == kStateRemove || action == kStateAdd || action == kStateToggle) {
                    entry->modal = modal;
                    if (entry->shellSurface)
                        entry->shellSurface->updateModal(modal);
                }
            } else if (entry->managedWindow && (state == m_atoms[NetWmStateMaximizedHorizontal] || state == m_atoms[NetWmStateMaximizedVertical])) {
                const bool maximized =
                        action == kStateAdd || (action == kStateToggle && !entry->managedWindow->isMaximized());
                if (action == kStateRemove || action == kStateAdd || action == kStateToggle) {
                    entry->managedWindow->setMaximized(maximized, m_windowManager->availableFrameRectAt(
                            entry->managedWindow->clientRect().center()));
                    break;
                }
            }
        }
    }
}

void XWaylandManager::readTitle(XWindow *entry)
{
    const auto read = [this, entry](xcb_atom_t property, xcb_atom_t type) {
        const xcb_get_property_cookie_t cookie =
                xcb_get_property(m_connection, 0, entry->window, property, type, 0, 1024);
        xcb_get_property_reply_t *reply = xcb_get_property_reply(m_connection, cookie, nullptr);
        if (!reply)
            return QString();

        QString value;
        const int length = xcb_get_property_value_length(reply);
        if (length > 0) {
            const char *data = static_cast<const char *>(xcb_get_property_value(reply));
            value = QString::fromUtf8(data, length);
        }
        free(reply);
        return value;
    };

    QString title = read(m_atoms[NetWmName], m_atoms[Utf8String]);
    if (title.isEmpty())
        title = read(m_atoms[WmName], XCB_ATOM_STRING);

    entry->title = title;
    if (entry->shellSurface)
        entry->shellSurface->updateTitle(title);
}

void XWaylandManager::readApplicationId(XWindow *entry)
{
    xcb_icccm_get_wm_class_reply_t wmClass = {};
    const xcb_get_property_cookie_t cookie = xcb_icccm_get_wm_class(m_connection, entry->window);
    if (!xcb_icccm_get_wm_class_reply(m_connection, cookie, &wmClass, nullptr))
        return;

    const char *identifier = wmClass.class_name && *wmClass.class_name ? wmClass.class_name : wmClass.instance_name;
    entry->applicationId = identifier ? QString::fromUtf8(identifier).toLower() : QString();
    xcb_icccm_get_wm_class_reply_wipe(&wmClass);
    if (entry->shellSurface)
        entry->shellSurface->updateApplicationId(entry->applicationId);
}

void XWaylandManager::readSizeHints(XWindow *entry)
{
    xcb_size_hints_t hints = {};
    const xcb_get_property_cookie_t cookie = xcb_icccm_get_wm_normal_hints(m_connection, entry->window);
    if (!xcb_icccm_get_wm_normal_hints_reply(m_connection, cookie, &hints, nullptr))
        return;

    entry->minimumSize = QSize();
    entry->maximumSize = QSize();
    if (hints.flags & XCB_ICCCM_SIZE_HINT_P_MIN_SIZE)
        entry->minimumSize = QSize(hints.min_width, hints.min_height);
    if (hints.flags & XCB_ICCCM_SIZE_HINT_P_MAX_SIZE)
        entry->maximumSize = QSize(hints.max_width, hints.max_height);
    if (hints.flags & (XCB_ICCCM_SIZE_HINT_US_POSITION | XCB_ICCCM_SIZE_HINT_P_POSITION)) {
        entry->positionSpecified = true;
        if (hints.flags & XCB_ICCCM_SIZE_HINT_P_POSITION)
            entry->geometry.moveTopLeft(QPoint(hints.x, hints.y));
    }

    if (entry->shellSurface)
        entry->shellSurface->updateSizeHints(entry->minimumSize, entry->maximumSize);
}

void XWaylandManager::readProtocols(XWindow *entry)
{
    entry->supportsDelete = false;
    entry->supportsTakeFocus = false;

    const xcb_get_property_cookie_t cookie =
            xcb_get_property(m_connection, 0, entry->window, m_atoms[WmProtocols], XCB_ATOM_ATOM, 0, 64);
    xcb_get_property_reply_t *reply = xcb_get_property_reply(m_connection, cookie, nullptr);
    if (!reply)
        return;

    const auto *atoms = static_cast<const xcb_atom_t *>(xcb_get_property_value(reply));
    const int count = xcb_get_property_value_length(reply) / int(sizeof(xcb_atom_t));
    for (int index = 0; index < count; ++index) {
        if (atoms[index] == m_atoms[WmDeleteWindow])
            entry->supportsDelete = true;
        else if (atoms[index] == m_atoms[WmTakeFocus])
            entry->supportsTakeFocus = true;
    }
    free(reply);
}

void XWaylandManager::readWindowType(XWindow *entry)
{
    entry->decorate = !entry->overrideRedirect;
    entry->dragIcon = false;

    const xcb_get_property_cookie_t cookie =
            xcb_get_property(m_connection, 0, entry->window, m_atoms[NetWmWindowType], XCB_ATOM_ATOM, 0, 64);
    xcb_get_property_reply_t *reply = xcb_get_property_reply(m_connection, cookie, nullptr);
    if (!reply)
        return;

    const auto *atoms = static_cast<const xcb_atom_t *>(xcb_get_property_value(reply));
    const int count = xcb_get_property_value_length(reply) / int(sizeof(xcb_atom_t));
    for (int index = 0; index < count; ++index) {
        const xcb_atom_t type = atoms[index];
        entry->dragIcon = entry->dragIcon || type == m_atoms[NetWmWindowTypeDnd];
        // Menus, toolbars, tooltips, dock and the like place themselves or carry no frame.
        if (type == m_atoms[NetWmWindowTypeToolbar] || type == m_atoms[NetWmWindowTypeDock]
            || type == m_atoms[NetWmWindowTypeMenu] || type == m_atoms[NetWmWindowTypeDropdownMenu]
            || type == m_atoms[NetWmWindowTypePopupMenu] || type == m_atoms[NetWmWindowTypeTooltip]
            || type == m_atoms[NetWmWindowTypeCombo] || type == m_atoms[NetWmWindowTypeDnd]
            || type == m_atoms[NetWmWindowTypeSplash]) {
            entry->decorate = false;
            break;
        }
    }
    free(reply);

    if (entry->unmanagedView)
        entry->unmanagedView->setInputTransparent(entry->dragIcon);
    if (entry->shellSurface)
        entry->shellSurface->updateDecorated(entry->decorate);
}

void XWaylandManager::readTransientFor(XWindow *entry)
{
    xcb_window_t prop = XCB_WINDOW_NONE;
    const xcb_get_property_cookie_t cookie = xcb_icccm_get_wm_transient_for(m_connection, entry->window);
    if (xcb_icccm_get_wm_transient_for_reply(m_connection, cookie, &prop, nullptr)) {
        entry->transientFor = prop;
    } else {
        entry->transientFor = XCB_WINDOW_NONE;
    }
    if (entry->shellSurface)
        entry->shellSurface->updateTransientFor(entry->transientFor);
}

void XWaylandManager::readWmState(XWindow *entry)
{
    const xcb_get_property_cookie_t cookie =
            xcb_get_property(m_connection, 0, entry->window, m_atoms[NetWmState], XCB_ATOM_ATOM, 0, 64);
    xcb_get_property_reply_t *reply = xcb_get_property_reply(m_connection, cookie, nullptr);
    if (!reply)
        return;

    bool modal = false;
    const auto *atoms = static_cast<const xcb_atom_t *>(xcb_get_property_value(reply));
    const int count = xcb_get_property_value_length(reply) / int(sizeof(xcb_atom_t));
    for (int index = 0; index < count; ++index) {
        if (atoms[index] == m_atoms[NetWmStateModal]) {
            modal = true;
            break;
        }
    }
    free(reply);

    entry->modal = modal;
    if (entry->shellSurface)
        entry->shellSurface->updateModal(entry->modal);
}

void XWaylandManager::readMotifHints(XWindow *entry)
{
    const xcb_get_property_cookie_t cookie =
            xcb_get_property(m_connection, 0, entry->window, m_atoms[MotifWmHints], m_atoms[MotifWmHints], 0, 5);
    xcb_get_property_reply_t *reply = xcb_get_property_reply(m_connection, cookie, nullptr);
    if (!reply)
        return;

    if (xcb_get_property_value_length(reply) >= int(sizeof(MwmHints))) {
        const auto *hints = static_cast<const MwmHints *>(xcb_get_property_value(reply));
        if (hints->flags & kMwmHintsDecorations) {
            entry->decorate = (hints->decorations != 0);
            if (entry->shellSurface)
                entry->shellSurface->updateDecorated(entry->decorate);
        }
    }
    free(reply);
}

void XWaylandManager::associate(XWindow *entry)
{
    if (entry->surface || entry->pendingSurfaceId == 0)
        return;

    struct wl_resource *resource = wl_client_get_object(m_server->client(), entry->pendingSurfaceId);
    if (!resource)
        return; // The surface has not reached us yet; a later one will trigger a retry.

    entry->surface = QWaylandSurface::fromResource(resource);
    if (debugEnabled())
        qInfo() << "XWM associated surface" << entry->surface << "with window" << Qt::hex << entry->window;
    if (!entry->surface)
        return;

    entry->pendingSurfaceId = 0;
    present(entry);
}

void XWaylandManager::retryPendingAssociations()
{
    for (XWindow *entry : std::as_const(m_windows)) {
        if (!entry->surface && entry->pendingSurfaceId != 0)
            associate(entry);
    }
}

void XWaylandManager::present(XWindow *entry)
{
    if (debugEnabled()) {
        qInfo() << "XWM present window" << Qt::hex << entry->window << Qt::dec << "mapped" << entry->mapped << "surface"
                << (entry->surface != nullptr) << "overrideRedirect" << entry->overrideRedirect << "decorate" << entry->decorate;
    }
    if (!entry->mapped || !entry->surface || entry->managedWindow || entry->unmanagedView)
        return;

    if (entry->overrideRedirect) {
        // Placed by the client, drawn above the window stack, never decorated.
        entry->unmanagedView = m_windowManager->addUnmanagedSurface(entry->surface, entry->geometry.topLeft());
        entry->unmanagedView->setInputTransparent(entry->dragIcon);
        return;
    }

    auto *shellSurface = new XShellSurface(this, entry->window, entry->surface);
    shellSurface->updateTitle(entry->title);
    shellSurface->updateApplicationId(entry->applicationId);
    shellSurface->updateSizeHints(entry->minimumSize, entry->maximumSize);
    shellSurface->updateTransientFor(entry->transientFor);
    shellSurface->updateModal(entry->modal);
    shellSurface->updateDecorated(entry->decorate);
    entry->shellSurface = shellSurface;
    entry->managedWindow = m_windowManager->addWindow(shellSurface);
    if (!entry->decorate || entry->positionSpecified) {
        entry->managedWindow->setPosition(entry->geometry.topLeft());
        entry->managedWindow->markPlaced();
    }
}

void XWaylandManager::withdraw(XWindow *entry)
{
    if (entry->managedWindow)
        m_windowManager->removeWindow(entry->managedWindow);
    if (entry->unmanagedView)
        m_windowManager->removePopup(entry->unmanagedView);

    entry->managedWindow = nullptr;
    entry->unmanagedView = nullptr;
    entry->shellSurface = nullptr;
    entry->surface = nullptr;
    entry->pendingSurfaceId = 0;
}

void XWaylandManager::setWmState(xcb_window_t window, quint32 state)
{
    const quint32 value[2] = { state, XCB_WINDOW_NONE };
    xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, window, m_atoms[WmState], m_atoms[WmState], 32, 2, value);
}

void XWaylandManager::resizeWindow(xcb_window_t window, const QPoint &position, const QSize &size)
{
    if (!m_connection)
        return;

    if (debugEnabled())
        qInfo() << "XWM resize" << Qt::hex << window << Qt::dec << "to" << size << "at" << position;

    const quint32 values[5] = { quint32(position.x()), quint32(position.y()), quint32(size.width()),
                                quint32(size.height()), 0 };
    xcb_configure_window(m_connection, window,
                         XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y | XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT
                                 | XCB_CONFIG_WINDOW_BORDER_WIDTH,
                         values);
    xcb_flush(m_connection);
}

void XWaylandManager::focusWindow(xcb_window_t window)
{
    if (!m_connection)
        return;

    const XWindow *entry = m_windows.value(window);
    if (entry && entry->supportsTakeFocus) {
        xcb_client_message_event_t message = {};
        message.response_type = XCB_CLIENT_MESSAGE;
        message.format = 32;
        message.window = window;
        message.type = m_atoms[WmProtocols];
        message.data.data32[0] = m_atoms[WmTakeFocus];
        message.data.data32[1] = XCB_TIME_CURRENT_TIME;
        xcb_send_event(m_connection, 0, window, XCB_EVENT_MASK_NO_EVENT, reinterpret_cast<const char *>(&message));
    }

    xcb_set_input_focus(m_connection, XCB_INPUT_FOCUS_POINTER_ROOT, window, XCB_TIME_CURRENT_TIME);
    xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, m_root, m_atoms[NetActiveWindow], XCB_ATOM_WINDOW, 32, 1,
                        &window);
    xcb_flush(m_connection);
}

void XWaylandManager::closeWindow(xcb_window_t window)
{
    if (!m_connection)
        return;

    const XWindow *entry = m_windows.value(window);
    if (entry && entry->supportsDelete) {
        xcb_client_message_event_t message = {};
        message.response_type = XCB_CLIENT_MESSAGE;
        message.format = 32;
        message.window = window;
        message.type = m_atoms[WmProtocols];
        message.data.data32[0] = m_atoms[WmDeleteWindow];
        message.data.data32[1] = XCB_TIME_CURRENT_TIME;
        xcb_send_event(m_connection, 0, window, XCB_EVENT_MASK_NO_EVENT, reinterpret_cast<const char *>(&message));
    } else {
        // A client that does not take WM_DELETE_WINDOW can only be killed.
        xcb_kill_client(m_connection, window);
    }
    xcb_flush(m_connection);
}

void XWaylandManager::setMaximizedState(xcb_window_t window, bool maximized)
{
    if (!m_connection)
        return;

    if (maximized) {
        const xcb_atom_t states[] = { m_atoms[NetWmStateMaximizedHorizontal], m_atoms[NetWmStateMaximizedVertical] };
        xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, window, m_atoms[NetWmState], XCB_ATOM_ATOM, 32,
                            quint32(std::size(states)), states);
    } else {
        xcb_delete_property(m_connection, window, m_atoms[NetWmState]);
    }
}

void XWaylandManager::setMinimizedState(xcb_window_t window, bool minimized)
{
    if (!m_connection)
        return;

    setWmState(window, minimized ? kIconicState : kNormalState);
    xcb_flush(m_connection);
}

} // namespace bqs
