#include "compositor/Compositor.hpp"
#include "compositor/Drag.hpp"
#include "compositor/SurfaceView.hpp"
#include "platform/XWaylandServer.hpp"
#include "platform/backend/NestedWindow.hpp"
#include "shell/Shell.hpp"
#include "shell/Desktop.hpp"
#include "apps/desktop/DesktopBackend.hpp"
#include "shell/MenuView.hpp"
#include "shell/ShellWidget.hpp"
#include "wm/Window.hpp"
#include "wm/WindowManager.hpp"
#ifdef BQS_HAVE_STYLE
#include <bqs/style/BQSStyle.hpp>
#endif

#include <QApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QProcess>
#include <QScreen>
#include <QSignalSpy>
#include <QScopeGuard>
#include <QButtonGroup>
#include <QAbstractButton>
#include <QPushButton>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTest>
#include <QTimer>
#include <QtPlugin>
#include <QWaylandOutput>
#include <QWaylandSeat>
#include <QWaylandSurface>
#include <qpa/qwindowsysteminterface.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>
#include <wayland-client.h>
#include "primary-selection-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "xdg-shell-client-protocol.h"
#include <wayland-server-core.h>
#include <xcb/xcb.h>

#include <algorithm>
#include <array>
#include <deque>
#include <functional>
#include <memory>
#include <optional>

Q_IMPORT_PLUGIN(BqsDmabufIntegrationPlugin)

namespace {

QImage readCurrentFrame()
{
    GLint viewport[4];
    glGetIntegerv(GL_VIEWPORT, viewport);
    QImage image(viewport[2], viewport[3], QImage::Format_RGBA8888);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_PACK_SKIP_ROWS, 0);
    glReadPixels(0, 0, image.width(), image.height(), GL_RGBA, GL_UNSIGNED_BYTE, image.bits());
    return image.flipped(Qt::Vertical);
}

//! A real Wayland client in a separate process, controlled through stdin.
class Probe final : public QWidget
{
public:
    QColor color = QColor(QStringLiteral("#22bb44"));
    int clicks = 0;
    void setColor(const QColor &value)
    {
        color = value;
        auto colors = palette();
        colors.setColor(QPalette::Window, color);
        setPalette(colors);
        setAutoFillBackground(true);
    }
    void report()
    {
        QJsonArray screens;
        for (QScreen *screen : QGuiApplication::screens()) {
            const QRect geometry = screen->geometry();
            screens.append(QJsonObject{{QStringLiteral("name"), screen->name()},
                                       {QStringLiteral("x"), geometry.x()}, {QStringLiteral("y"), geometry.y()},
                                       {QStringLiteral("width"), geometry.width()}, {QStringLiteral("height"), geometry.height()},
                                       {QStringLiteral("ratio"), screen->devicePixelRatio()},
                                       {QStringLiteral("refresh"), screen->refreshRate()}});
        }
        const QJsonObject report{{QStringLiteral("screens"), screens}, {QStringLiteral("clicks"), clicks},
                                  {QStringLiteral("width"), width()}, {QStringLiteral("height"), height()},
                                  {QStringLiteral("windowRatio"), devicePixelRatioF()},
                                  {QStringLiteral("screen"), windowHandle() && windowHandle()->screen()
                                          ? windowHandle()->screen()->name() : QString()}};
        const QByteArray line = QJsonDocument(report).toJson(QJsonDocument::Compact) + '\n';
        ::write(STDOUT_FILENO, line.constData(), line.size());
    }
protected:
    void mousePressEvent(QMouseEvent *) override { ++clicks; report(); }
};

int runProbe(QApplication &app)
{
    Probe probe;
    probe.setColor(probe.color);
    probe.setWindowTitle(QStringLiteral("BQS multi-display probe"));
    probe.resize(320, 220);
    probe.show();
    QTimer reporting;
    QObject::connect(&reporting, &QTimer::timeout, &probe, [&] { probe.report(); });
    reporting.start(50);
    QByteArray input;
    QSocketNotifier notifier(STDIN_FILENO, QSocketNotifier::Read);
    QObject::connect(&notifier, &QSocketNotifier::activated, &probe, [&] {
        char bytes[1024];
        const auto count = ::read(STDIN_FILENO, bytes, sizeof(bytes));
        if (count <= 0) {
            app.quit();
            return;
        }
        input.append(bytes, count);
        while (input.contains('\n')) {
            const int end = input.indexOf('\n');
            const QByteArray command = input.left(end);
            input.remove(0, end + 1);
            if (command.startsWith("color ")) {
                probe.setColor(QColor(QString::fromUtf8(command.mid(6))));
                probe.update();
            } else if (command.startsWith("fullscreen ")) {
                for (QScreen *screen : QGuiApplication::screens()) {
                    if (screen->name() == QString::fromUtf8(command.mid(11))) {
                        probe.windowHandle()->setScreen(screen);
                        probe.showFullScreen();
                    }
                }
            } else if (command == "normal") {
                probe.showNormal();
            }
            probe.report();
        }
    });
    probe.report();
    return app.exec();
}

constexpr char kTextType[] = "text/plain;charset=utf-8";

using Dispatch = std::function<bool()>;

//! A Wayland client that copies, pastes and is dragged to, in this process.
class ClipboardClient final
{
public:
    struct Source
    {
        explicit Source(const QByteArray &data) : data(data) {}
        wl_data_source *proxy = nullptr;
        QByteArray data;
        int cancelled = 0;
        //! What a drag of it has come to so far.
        QStringList events;
    };
    struct Device
    {
        ClipboardClient *client = nullptr;
        wl_data_device *proxy = nullptr;
        wl_data_offer *selection = nullptr;
        wl_data_offer *drag = nullptr;
        QMap<wl_data_offer *, QStringList> types;
        QStringList events;
    };

    explicit ClipboardClient(bqs::Compositor *compositor, int dataVersion = 3)
        : m_server(compositor), m_dataVersion(dataVersion)
    {
    }
    ~ClipboardClient()
    {
        if (display)
            wl_display_disconnect(display);
        if (m_peer)
            wl_client_destroy(m_peer);
    }
    Q_DISABLE_COPY(ClipboardClient)

    //! Dispatch, then setUp().
    bool connect()
    {
        int sockets[2];
        if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) != 0)
            return false;
        m_peer = wl_client_create(m_server->display(), sockets[0]);
        display = wl_display_connect_to_fd(sockets[1]);
        if (!m_peer || !display)
            return false;
        static const wl_registry_listener listener{
            [](void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t) {
                auto *self = static_cast<ClipboardClient *>(data);
                const auto bind = [&](auto *&global, const wl_interface *type, uint32_t version) {
                    if (qstrcmp(interface, type->name) == 0)
                        global = static_cast<std::remove_reference_t<decltype(global)>>(
                                wl_registry_bind(registry, name, type, version));
                };
                bind(self->m_compositor, &wl_compositor_interface, 4);
                bind(self->m_seat, &wl_seat_interface, 4);
                bind(self->m_manager, &wl_data_device_manager_interface, self->m_dataVersion);
                bind(self->m_shm, &wl_shm_interface, 1);
                bind(self->m_shell, &xdg_wm_base_interface, 1);
                bind(self->m_primaryManager, &zwp_primary_selection_device_manager_v1_interface, 1);
            },
            [](void *, wl_registry *, uint32_t) {},
        };
        wl_registry_add_listener(wl_display_get_registry(display), &listener, this);
        return true;
    }

    bool setUp()
    {
        if (!m_compositor || !m_seat || !m_manager || !m_primaryManager)
            return false;
        addDevice();
        addPrimaryDevice();
        surface = wl_compositor_create_surface(m_compositor);
        static const wl_pointer_listener listener{
            [](void *data, wl_pointer *, uint32_t, wl_surface *, wl_fixed_t, wl_fixed_t) { saw(data, "enter"); },
            [](void *data, wl_pointer *, uint32_t, wl_surface *) { saw(data, "leave"); },
            [](void *, wl_pointer *, uint32_t, wl_fixed_t, wl_fixed_t) {},
            [](void *data, wl_pointer *, uint32_t, uint32_t, uint32_t, uint32_t state) {
                saw(data, state == WL_POINTER_BUTTON_STATE_PRESSED ? "press" : "release");
            },
            [](void *, wl_pointer *, uint32_t, uint32_t, wl_fixed_t) {},
            {}, {}, {}, {}, {}, {},
        };
        wl_pointer_add_listener(wl_seat_get_pointer(m_seat), &listener, this);
        return true;
    }

    //! Make the surface a window of 200 by 150 pixels.
    void map(const QColor &color)
    {
        static const xdg_surface_listener listener{
            [](void *data, xdg_surface *role, uint32_t serial) {
                auto *self = static_cast<ClipboardClient *>(data);
                xdg_surface_ack_configure(role, serial);
                wl_surface_attach(self->surface, self->m_buffer, 0, 0);
                wl_surface_damage(self->surface, 0, 0, 200, 150);
                wl_surface_commit(self->surface);
            },
        };
        m_buffer = createBuffer({200, 150}, color);
        xdg_surface *role = xdg_wm_base_get_xdg_surface(m_shell, surface);
        xdg_surface_add_listener(role, &listener, this);
        xdg_surface_get_toplevel(role);
        wl_surface_commit(surface);
    }

    void startDrag(const Source &source, wl_surface *icon = nullptr) const
    {
        wl_data_device_start_drag(devices.front().proxy, source.proxy, surface, icon, 0);
    }
    //! Take the drag over a surface of this client as \a type.
    void answerDrag(const char *type, uint actions, uint preferred)
    {
        wl_data_offer_accept(devices.front().drag, 0, type);
        if (m_dataVersion >= 3)
            wl_data_offer_set_actions(devices.front().drag, actions, preferred);
    }
    void finishDrag() const
    {
        if (m_dataVersion >= 3)
            wl_data_offer_finish(devices.front().drag);
        wl_data_offer_destroy(devices.front().drag);
    }

    wl_buffer *createBuffer(const QSize &size, const QColor &color)
    {
        const int stride = size.width() * 4, bytes = stride * size.height();
        const int fd = memfd_create("bqs-test", MFD_CLOEXEC);
        const QByteArray row(reinterpret_cast<const char *>(QList<QRgb>(size.width(), color.rgba()).constData()), stride);
        for (int y = 0; y < size.height(); ++y) {
            [[maybe_unused]] const auto written = ::write(fd, row.constData(), row.size());
        }
        wl_shm_pool *pool = wl_shm_create_pool(m_shm, fd, bytes);
        wl_buffer *buffer = wl_shm_pool_create_buffer(pool, 0, size.width(), size.height(), stride,
                                                      WL_SHM_FORMAT_ARGB8888);
        wl_shm_pool_destroy(pool);
        ::close(fd);
        return buffer;
    }
    wl_surface *createSurface() const { return wl_compositor_create_surface(m_compositor); }

    void addDevice()
    {
        static const wl_data_offer_listener offerListener{
            [](void *data, wl_data_offer *offer, const char *type) {
                static_cast<Device *>(data)->types[offer].append(QString::fromUtf8(type));
            },
            [](void *data, wl_data_offer *, uint32_t actions) {
                static_cast<Device *>(data)->client->sourceActions = actions;
            },
            [](void *data, wl_data_offer *, uint32_t action) {
                static_cast<Device *>(data)->client->dragAction = action;
            },
        };
        static const auto at = [](wl_fixed_t x, wl_fixed_t y) {
            return QStringLiteral(" %1,%2").arg(wl_fixed_to_int(x)).arg(wl_fixed_to_int(y));
        };
        static const wl_data_device_listener listener{
            [](void *data, wl_data_device *, wl_data_offer *offer) {
                // An earlier one may have had the same address.
                static_cast<Device *>(data)->types.remove(offer);
                wl_data_offer_add_listener(offer, &offerListener, data);
            },
            [](void *data, wl_data_device *, uint32_t, wl_surface *, wl_fixed_t x, wl_fixed_t y, wl_data_offer *offer) {
                static_cast<Device *>(data)->events.append("enter" + at(x, y));
                static_cast<Device *>(data)->drag = offer;
            },
            [](void *data, wl_data_device *) { static_cast<Device *>(data)->events.append("leave"); },
            [](void *data, wl_data_device *, uint32_t, wl_fixed_t x, wl_fixed_t y) {
                static_cast<Device *>(data)->events.append("motion" + at(x, y));
            },
            [](void *data, wl_data_device *) { static_cast<Device *>(data)->events.append("drop"); },
            [](void *data, wl_data_device *, wl_data_offer *offer) { static_cast<Device *>(data)->selection = offer; },
        };
        Device &device = devices.emplace_back();
        device.client = this;
        device.proxy = wl_data_device_manager_get_data_device(m_manager, m_seat);
        wl_data_device_add_listener(device.proxy, &listener, &device);
    }

    //! Offer \a source, which must live on, to a middle click.
    void mark(Source *source) const
    {
        static const zwp_primary_selection_source_v1_listener listener{
            [](void *data, zwp_primary_selection_source_v1 *, const char *, int32_t fd) { write(data, fd); },
            [](void *data, zwp_primary_selection_source_v1 *proxy) {
                ++static_cast<Source *>(data)->cancelled;
                zwp_primary_selection_source_v1_destroy(proxy);
            },
        };
        auto *proxy = zwp_primary_selection_device_manager_v1_create_source(m_primaryManager);
        zwp_primary_selection_source_v1_add_listener(proxy, &listener, source);
        zwp_primary_selection_source_v1_offer(proxy, kTextType);
        zwp_primary_selection_device_v1_set_selection(m_primaryDevice, proxy, 0);
    }
    QByteArray pasteMarked(const Dispatch &dispatch) const
    {
        if (!marked || !m_markedTypes.value(marked).contains(QLatin1String(kTextType)))
            return "not offered";
        return read([this](int fd) { zwp_primary_selection_offer_v1_receive(marked, kTextType, fd); }, dispatch);
    }

    QWaylandSurface *serverSurface() const
    {
        return QWaylandSurface::fromResource(
                wl_client_get_object(m_peer, wl_proxy_get_id(reinterpret_cast<wl_proxy *>(surface))));
    }
    bool focus() const { return m_server->defaultSeat()->setKeyboardFocus(serverSurface()); }

    //! With \a actions it is for a drag.
    void offer(Source *source, const QList<QByteArray> &types, uint actions = 0) const
    {
        static const wl_data_source_listener listener{
            [](void *data, wl_data_source *, const char *type) {
                static_cast<Source *>(data)->events.append("target " + QString::fromUtf8(type));
            },
            [](void *data, wl_data_source *, const char *, int32_t fd) { write(data, fd); },
            // As GTK does: a cancelled source is of no more use.
            [](void *data, wl_data_source *proxy) {
                ++static_cast<Source *>(data)->cancelled;
                wl_data_source_destroy(proxy);
            },
            [](void *data, wl_data_source *) { static_cast<Source *>(data)->events.append("dropped"); },
            [](void *data, wl_data_source *) { static_cast<Source *>(data)->events.append("finished"); },
            [](void *data, wl_data_source *, uint32_t action) {
                static_cast<Source *>(data)->events.append(QString("action %1").arg(action));
            },
        };
        source->proxy = wl_data_device_manager_create_data_source(m_manager);
        wl_data_source_add_listener(source->proxy, &listener, source);
        for (const QByteArray &type : types)
            wl_data_source_offer(source->proxy, type);
        if (actions && m_dataVersion >= 3)
            wl_data_source_set_actions(source->proxy, actions);
    }
    void copy(const Source &source) const { wl_data_device_set_selection(devices.front().proxy, source.proxy, 0); }

    QStringList types() const { return devices.front().types.value(devices.front().selection); }
    QByteArray paste(const char *type, const Dispatch &dispatch) const
    {
        return types().contains(QLatin1String(type)) ? receive(devices.front().selection, type, dispatch)
                                                     : "not offered";
    }
    static QByteArray receive(wl_data_offer *offer, const char *type, const Dispatch &dispatch)
    {
        return offer ? read([&](int fd) { wl_data_offer_receive(offer, type, fd); }, dispatch) : "no offer";
    }

    wl_display *display = nullptr;
    wl_surface *surface = nullptr;
    std::deque<Device> devices; // Its elements stay where they are.
    zwp_primary_selection_offer_v1 *marked = nullptr;
    QStringList pointerEvents;
    //! What a drop on this client would do.
    uint dragAction = 0;
    //! What the source of the drag over this client allows.
    uint sourceActions = 0;

private:
    static void saw(void *client, const char *event)
    {
        static_cast<ClipboardClient *>(client)->pointerEvents.append(QString::fromLatin1(event));
    }

    void addPrimaryDevice()
    {
        static const zwp_primary_selection_offer_v1_listener offerListener{
            [](void *data, zwp_primary_selection_offer_v1 *offer, const char *type) {
                static_cast<ClipboardClient *>(data)->m_markedTypes[offer].append(QString::fromUtf8(type));
            },
        };
        static const zwp_primary_selection_device_v1_listener listener{
            [](void *data, zwp_primary_selection_device_v1 *, zwp_primary_selection_offer_v1 *offer) {
                zwp_primary_selection_offer_v1_add_listener(offer, &offerListener, data);
            },
            [](void *data, zwp_primary_selection_device_v1 *, zwp_primary_selection_offer_v1 *offer) {
                static_cast<ClipboardClient *>(data)->marked = offer;
            },
        };
        m_primaryDevice = zwp_primary_selection_device_manager_v1_get_device(m_primaryManager, m_seat);
        zwp_primary_selection_device_v1_add_listener(m_primaryDevice, &listener, this);
    }

    //! Send the data of \a source. There is room for it: nobody reads while this writes.
    static void write(void *source, int fd)
    {
        const QByteArray &bytes = static_cast<Source *>(source)->data;
        fcntl(fd, F_SETPIPE_SZ, 1024 * 1024);
        [[maybe_unused]] const auto written = ::write(fd, bytes.constData(), bytes.size());
        ::close(fd);
    }

    static QByteArray read(const std::function<void(int)> &request, const Dispatch &dispatch)
    {
        int fds[2];
        if (::pipe2(fds, O_CLOEXEC) != 0)
            return "no pipe";
        fcntl(fds[0], F_SETFL, O_NONBLOCK);
        request(fds[1]);
        ::close(fds[1]);
        QByteArray result;
        const auto closeFd = qScopeGuard([&] { ::close(fds[0]); });
        for (QDeadlineTimer deadline(5000); !deadline.hasExpired() && dispatch();) {
            char bytes[65536];
            const auto count = ::read(fds[0], bytes, sizeof(bytes));
            if (count == 0)
                return result;
            if (count > 0)
                result.append(bytes, count);
        }
        return "never finished";
    }

    bqs::Compositor *m_server;
    int m_dataVersion;
    wl_client *m_peer = nullptr;
    wl_shm *m_shm = nullptr;
    xdg_wm_base *m_shell = nullptr;
    wl_buffer *m_buffer = nullptr;
    wl_compositor *m_compositor = nullptr;
    wl_seat *m_seat = nullptr;
    wl_data_device_manager *m_manager = nullptr;
    zwp_primary_selection_device_manager_v1 *m_primaryManager = nullptr;
    zwp_primary_selection_device_v1 *m_primaryDevice = nullptr;
    QMap<zwp_primary_selection_offer_v1 *, QStringList> m_markedTypes;
};

bool dispatchClients(bqs::Compositor *compositor, const QList<ClipboardClient *> &clients)
{
    for (int i = 0; i < 3; ++i) {
        for (ClipboardClient *client : clients) {
            if (client->display && wl_display_flush(client->display) < 0)
                return false;
        }
        if (wl_event_loop_dispatch(wl_display_get_event_loop(compositor->display()), 0) < 0)
            return false;
        QCoreApplication::processEvents();
        wl_display_flush_clients(compositor->display());
        for (ClipboardClient *client : clients) {
            // Not wl_display_dispatch(): it waits for more if there was nothing for the client itself.
            if (!client->display)
                continue;
            while (wl_display_prepare_read(client->display) != 0) {
                if (wl_display_dispatch_pending(client->display) < 0)
                    return false;
            }
            pollfd fd{wl_display_get_fd(client->display), POLLIN, 0};
            if (poll(&fd, 1, 0) > 0) {
                if (wl_display_read_events(client->display) < 0)
                    return false;
            } else {
                wl_display_cancel_read(client->display);
            }
            if (wl_display_dispatch_pending(client->display) < 0)
                return false;
        }
    }
    return true;
}

//! An X11 client that copies and pastes, by ICCCM and in pieces if need be.
class X11Client final
{
public:
    explicit X11Client(const QString &display) : m_connection(xcb_connect(display.toLatin1(), nullptr))
    {
        if (!isConnected())
            return;
        const xcb_screen_t *screen = xcb_setup_roots_iterator(xcb_get_setup(m_connection)).data;
        m_window = xcb_generate_id(m_connection);
        // Without a background it paints nothing, and B.QS never sees a window.
        const uint32_t values[] = {screen->white_pixel, XCB_EVENT_MASK_PROPERTY_CHANGE};
        xcb_create_window(m_connection, XCB_COPY_FROM_PARENT, m_window, screen->root, 0, 0, 200, 100, 0,
                          XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual,
                          XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK, values);
    }
    ~X11Client() { xcb_disconnect(m_connection); }
    Q_DISABLE_COPY(X11Client)

    bool isConnected() const { return !xcb_connection_has_error(m_connection); }
    void map()
    {
        xcb_map_window(m_connection, m_window);
        xcb_flush(m_connection);
    }
    void sync() { atom("SYNC"); }
    void unmap()
    {
        xcb_unmap_window(m_connection, m_window);
        xcb_flush(m_connection);
    }
    void destroyWindow()
    {
        xcb_destroy_window(m_connection, m_window);
        xcb_flush(m_connection);
    }

    xcb_atom_t atom(const QByteArray &name)
    {
        if (!m_atoms.contains(name)) {
            auto *reply = xcb_intern_atom_reply(
                    m_connection, xcb_intern_atom(m_connection, 0, name.size(), name.constData()), nullptr);
            m_atoms.insert(name, reply ? reply->atom : xcb_atom_t(XCB_ATOM_NONE));
            free(reply);
        }
        return m_atoms.value(name);
    }
    QByteArray atomBytes(const QByteArray &name)
    {
        const xcb_atom_t value = atom(name);
        return QByteArray(reinterpret_cast<const char *>(&value), sizeof(value));
    }

    //! Own the selection with \a data by target; nothing gives it up.
    void copy(const QMap<QByteArray, QByteArray> &data, const QByteArray &selection = "CLIPBOARD")
    {
        m_data = data;
        xcb_set_selection_owner(m_connection, data.isEmpty() ? xcb_window_t(XCB_WINDOW_NONE) : m_window,
                                atom(selection), XCB_CURRENT_TIME);
        xcb_flush(m_connection);
    }

    QByteArray convert(const QByteArray &target, const Dispatch &dispatch, const QByteArray &selection = "CLIPBOARD")
    {
        m_received.reset();
        m_result.clear();
        m_inPieces = false;
        xcb_convert_selection(m_connection, m_window, atom(selection), atom(target), atom("RESULT"),
                              XCB_CURRENT_TIME);
        xcb_flush(m_connection);
        for (QDeadlineTimer deadline(5000); !deadline.hasExpired() && dispatch();) {
            if (m_received)
                return *m_received ? m_result : "refused";
        }
        return "never finished";
    }

    //! Take drops, by XDND. The answers are in answer, and what happens in dragEvents.
    void acceptDrops()
    {
        const uint32_t version = 5;
        xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, m_window, atom("XdndAware"), XCB_ATOM_ATOM, 32, 1,
                            &version);
        xcb_flush(m_connection);
    }
    void finishDrop(const QByteArray &action)
    {
        send(m_dragSource, "XdndFinished", {m_window, !action.isEmpty(), action.isEmpty() ? 0 : atom(action)});
    }

    //! Drag \a data like a toolkit does, with a picture right under the pointer.
    void startDrag(const QMap<QByteArray, QByteArray> &data)
    {
        const xcb_screen_t *screen = xcb_setup_roots_iterator(xcb_get_setup(m_connection)).data;
        m_icon = xcb_generate_id(m_connection);
        const uint32_t values[] = {screen->black_pixel, 1};
        xcb_create_window(m_connection, XCB_COPY_FROM_PARENT, m_icon, screen->root, 0, 0, 16, 16, 0,
                          XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual,
                          XCB_CW_BACK_PIXEL | XCB_CW_OVERRIDE_REDIRECT, values);
        const xcb_atom_t type = atom("_NET_WM_WINDOW_TYPE_DND");
        xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, m_icon, atom("_NET_WM_WINDOW_TYPE"), XCB_ATOM_ATOM,
                            32, 1, &type);
        xcb_map_window(m_connection, m_icon);
        m_dragTypes.clear();
        for (auto it = data.cbegin(); it != data.cend(); ++it) {
            const xcb_atom_t target = atom(it.key());
            if (it.key() != "DELETE")
                m_dragTypes.append(target);
        }
        xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, m_window, atom("XdndTypeList"), XCB_ATOM_ATOM, 32,
                            m_dragTypes.size(), m_dragTypes.constData());
        const xcb_atom_t actions[] = {atom("XdndActionCopy"), atom("XdndActionMove")};
        xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, m_window, atom("XdndActionList"), XCB_ATOM_ATOM, 32,
                            data.contains("DELETE") ? 2 : 1, actions);
        m_target = XCB_WINDOW_NONE;
        dragEvents.clear();
        copy(data, "XdndSelection");
    }
    //! Look for the window at \a position as they do: the topmost that takes drops, but not the picture.
    void moveDrag(const QPoint &position, const QByteArray &action)
    {
        const xcb_window_t root = xcb_setup_roots_iterator(xcb_get_setup(m_connection)).data->root;
        const uint32_t place[] = {uint32_t(position.x()), uint32_t(position.y())};
        xcb_configure_window(m_connection, m_icon, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y, place);
        auto *tree = xcb_query_tree_reply(m_connection, xcb_query_tree(m_connection, root), nullptr);
        const auto freeTree = qScopeGuard([&] { free(tree); });
        xcb_window_t found = XCB_WINDOW_NONE;
        for (int i = xcb_query_tree_children_length(tree) - 1; i >= 0 && !found; --i) {
            const xcb_window_t child = xcb_query_tree_children(tree)[i];
            auto *attributes = xcb_get_window_attributes_reply(
                    m_connection, xcb_get_window_attributes(m_connection, child), nullptr);
            auto *geometry = xcb_get_geometry_reply(m_connection, xcb_get_geometry(m_connection, child), nullptr);
            if (child != m_icon && attributes && attributes->map_state == XCB_MAP_STATE_VIEWABLE && geometry
                && QRect(geometry->x, geometry->y, geometry->width, geometry->height).contains(position)) {
                found = child;
            }
            free(attributes);
            free(geometry);
        }
        if (found != m_target) {
            leaveDrag();
            m_target = found;
            Message enter{m_window, 5u << 24 | (m_dragTypes.size() > 3 ? 1u : 0u)};
            std::copy_n(m_dragTypes.cbegin(), std::min<qsizetype>(3, m_dragTypes.size()), enter.begin() + 2);
            send(m_target, "XdndEnter", enter);
        }
        send(m_target, "XdndPosition", {m_window, 0, uint32_t(position.x()) << 16 | uint32_t(position.y()),
                                        XCB_CURRENT_TIME, atom(action)});
    }
    void leaveDrag()
    {
        if (m_target)
            send(m_target, "XdndLeave", {m_window});
        m_target = XCB_WINDOW_NONE;
        m_accepted = false;
    }
    //! The button is up.
    void dropDrag()
    {
        if (m_accepted)
            send(m_target, "XdndDrop", {m_window, 0, XCB_CURRENT_TIME});
        else
            leaveDrag();
        xcb_destroy_window(m_connection, m_icon);
        xcb_flush(m_connection);
    }
    bool isOver(const X11Client &other) const { return m_target == other.m_window; }

    QStringList dragEvents;
    //! What the source of the drag over its window allows.
    QByteArrayList dragActions;
    //! What it does with what is dropped here, or nothing if it does not want it.
    QByteArray answer;

    void dispatch()
    {
        while (xcb_generic_event_t *event = xcb_poll_for_event(m_connection)) {
            const int type = event->response_type & 0x7f;
            if (type == XCB_CLIENT_MESSAGE) {
                handleDrag(*reinterpret_cast<xcb_client_message_event_t *>(event));
            } else if (type == XCB_SELECTION_NOTIFY) {
                if (reinterpret_cast<xcb_selection_notify_event_t *>(event)->property == XCB_ATOM_NONE)
                    m_received = false;
                else
                    readResult();
            } else if (type == XCB_SELECTION_REQUEST) {
                serve(*reinterpret_cast<xcb_selection_request_event_t *>(event));
            } else if (type == XCB_PROPERTY_NOTIFY) {
                const auto *notify = reinterpret_cast<xcb_property_notify_event_t *>(event);
                if (notify->state == XCB_PROPERTY_NEW_VALUE && notify->window == m_window && m_inPieces
                    && notify->atom == atom("RESULT")) {
                    readResult();
                } else if (notify->state == XCB_PROPERTY_DELETE && m_pieces.contains(notify->window)) {
                    sendPiece(notify->window);
                }
            }
            free(event);
        }
        xcb_flush(m_connection);
    }

private:
    struct Pieces
    {
        xcb_atom_t property, type;
        QByteArray rest;
    };

    using Message = std::array<uint32_t, 5>;
    void send(xcb_window_t window, const QByteArray &type, const Message &data)
    {
        xcb_client_message_event_t event = {};
        event.response_type = XCB_CLIENT_MESSAGE;
        event.format = 32;
        event.window = window;
        event.type = atom(type);
        std::copy(data.begin(), data.end(), event.data.data32);
        xcb_send_event(m_connection, 0, window, 0, reinterpret_cast<const char *>(&event));
        xcb_flush(m_connection);
    }
    void handleDrag(const xcb_client_message_event_t &event)
    {
        const uint32_t *data = event.data.data32;
        if (event.type == atom("XdndEnter")) {
            m_dragSource = data[0];
            dragEvents.append("enter");
        } else if (event.type == atom("XdndPosition")) {
            dragActions.clear();
            auto *reply = xcb_get_property_reply(m_connection,
                                                 xcb_get_property(m_connection, 0, m_dragSource, atom("XdndActionList"),
                                                                  XCB_ATOM_ATOM, 0, 16), nullptr);
            for (int i = 0; reply && i < xcb_get_property_value_length(reply) / 4; ++i)
                dragActions.append(atomName(static_cast<const xcb_atom_t *>(xcb_get_property_value(reply))[i]).mid(10));
            free(reply);
            dragEvents.append(QStringLiteral("at %1,%2 %3").arg(data[2] >> 16).arg(data[2] & 0xffff)
                                      .arg(QString::fromLatin1(atomName(data[4]).mid(10))));
            send(m_dragSource, "XdndStatus", {m_window, !answer.isEmpty(), 0, 0, answer.isEmpty() ? 0 : atom(answer)});
        } else if (event.type == atom("XdndLeave")) {
            dragEvents.append("leave");
        } else if (event.type == atom("XdndDrop")) {
            dragEvents.append("drop");
        } else if (event.type == atom("XdndStatus")) {
            m_accepted = data[1] & 1;
            dragEvents.append(m_accepted ? QString::fromLatin1(atomName(data[4]).mid(10)) : QStringLiteral("no"));
        } else if (event.type == atom("XdndFinished")) {
            dragEvents.append(data[1] & 1 ? QString::fromLatin1("finished " + atomName(data[2]).mid(10))
                                          : QStringLiteral("failed"));
        }
    }
    QByteArray atomName(xcb_atom_t value)
    {
        auto *reply = xcb_get_atom_name_reply(m_connection, xcb_get_atom_name(m_connection, value), nullptr);
        const QByteArray name = reply ? QByteArray(xcb_get_atom_name_name(reply), xcb_get_atom_name_name_length(reply))
                                      : QByteArray();
        free(reply);
        return name;
    }

    void readResult()
    {
        auto *reply = xcb_get_property_reply(m_connection,
                                             xcb_get_property(m_connection, 1, m_window, atom("RESULT"),
                                                              XCB_GET_PROPERTY_TYPE_ANY, 0, 1 << 24),
                                             nullptr);
        const auto freeReply = qScopeGuard([&] { free(reply); });
        if (!m_inPieces && reply->type == atom("INCR")) {
            m_inPieces = true;
            return;
        }
        const int size = xcb_get_property_value_length(reply);
        m_result.append(static_cast<const char *>(xcb_get_property_value(reply)), size);
        if (!m_inPieces || size == 0)
            m_received = true;
    }

    void serve(const xcb_selection_request_event_t &request)
    {
        const auto set = [&](xcb_atom_t type, int format, const QByteArray &data) {
            xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, request.requestor, request.property, type, format,
                                data.size() / (format / 8), data.constData());
        };
        bool answered = true;
        const QByteArray target = m_atoms.key(request.target);
        if (request.target == atom("TARGETS")) {
            QByteArray targets = atomBytes("TARGETS");
            for (auto it = m_data.cbegin(); it != m_data.cend(); ++it)
                targets += atomBytes(it.key());
            set(XCB_ATOM_ATOM, 32, targets);
        } else if (!m_data.contains(target)) {
            answered = false;
        } else if (target == "DELETE") {
            dragEvents.append("delete");
            set(atom("NULL"), 32, {});
        } else if (m_data.value(target).size() < 50000) {
            set(request.target, 8, m_data.value(target));
        } else {
            const uint32_t events = XCB_EVENT_MASK_PROPERTY_CHANGE;
            xcb_change_window_attributes(m_connection, request.requestor, XCB_CW_EVENT_MASK, &events);
            m_pieces.insert(request.requestor, {request.property, request.target, m_data.value(target)});
            set(atom("INCR"), 32, QByteArray(4, '\0'));
        }
        xcb_selection_notify_event_t notify = {};
        notify.response_type = XCB_SELECTION_NOTIFY;
        notify.requestor = request.requestor;
        notify.selection = request.selection;
        notify.target = request.target;
        notify.property = answered ? request.property : xcb_atom_t(XCB_ATOM_NONE);
        xcb_send_event(m_connection, 0, request.requestor, 0, reinterpret_cast<const char *>(&notify));
    }

    void sendPiece(xcb_window_t requestor)
    {
        Pieces &pieces = m_pieces[requestor];
        const QByteArray piece = pieces.rest.left(50000);
        pieces.rest.remove(0, piece.size());
        xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, requestor, pieces.property, pieces.type, 8,
                            piece.size(), piece.constData());
        if (piece.isEmpty())
            m_pieces.remove(requestor);
    }

    xcb_connection_t *m_connection;
    xcb_window_t m_window = XCB_WINDOW_NONE;
    QHash<QByteArray, xcb_atom_t> m_atoms;
    QMap<QByteArray, QByteArray> m_data;
    QHash<xcb_window_t, Pieces> m_pieces;
    std::optional<bool> m_received;
    QByteArray m_result;
    bool m_inPieces = false;
    xcb_window_t m_dragSource = XCB_WINDOW_NONE;
    xcb_window_t m_icon = XCB_WINDOW_NONE;
    xcb_window_t m_target = XCB_WINDOW_NONE;
    QList<xcb_atom_t> m_dragTypes;
    bool m_accepted = false;
};

//! B.QS on one display, not initialized yet.
struct NestedDesktop
{
    NestedDesktop() : window(&compositor, QStringLiteral("Nested-1"))
    {
        compositor.setSocketName(QStringLiteral("bqs-nested-%1").arg(QCoreApplication::applicationPid()).toUtf8());
        const QWaylandOutputMode mode({640, 480}, 60000);
        window.resize(mode.size());
        compositor.addOutput({{QStringLiteral("Nested-1"), mode, {}, 96, true, true},
                              QStringLiteral("Nested test"), {}, {mode}, true}, &window);
        window.show();
    }

    bqs::Compositor compositor;
    bqs::NestedWindow window;
};

//! The same with the Xwayland that main() keeps from the other tests.
struct X11Desktop : NestedDesktop
{
    X11Desktop()
    {
        qunsetenv("BQS_NO_XWAYLAND");
        compositor.initialize();
        qputenv("BQS_NO_XWAYLAND", "1");
        server = compositor.findChild<bqs::platform::XWaylandServer *>();
    }

    static bool isPossible() { return !QStandardPaths::findExecutable(QStringLiteral("Xwayland")).isEmpty(); }
    bool hasX11() const { return server && !server->display().isEmpty(); }
    bool x11HasKeyboard() const
    {
        const QWaylandSurface *focus = compositor.defaultSeat()->keyboardFocus();
        return focus && focus->waylandClient() == server->client();
    }

    bqs::platform::XWaylandServer *server = nullptr;
};

}

class MultiDisplayTest final : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void initTestCase()
    {
        // The user's Deskbar pins would add rows to every shell built here.
        qputenv("BQS_DESKBAR_SETTINGS_FILE", m_pins.filePath(QStringLiteral("deskbar.ini")).toUtf8());
    }
    void extendedDesktop();
    void wallpaperOnBothDisplays();
    void keysReachEveryClientKeyboard_data();
    void keysReachEveryClientKeyboard();
    void copyOutlivesRepeatedSetSelection();
    void dragBetweenClients_data();
    void dragBetweenClients();
    void clipboardCrossesToX11();
    void middleClickPastesWhatIsMarked();
    void dragCrossesToX11();
    void kmsKeysReachLauncherSearch();
    void altTabWindowFocus_data();
    void altTabWindowFocus();
    void printScreenSavesBothDisplays();
    void subsurfaceTree();

private:
    QTemporaryDir m_pins;
};

void MultiDisplayTest::printScreenSavesBothDisplays()
{
    QTemporaryDir temporary;
    QVERIFY(QDir().mkpath(temporary.filePath(QStringLiteral("config"))));
    QFile userDirs(temporary.filePath(QStringLiteral("config/user-dirs.dirs")));
    QVERIFY(userDirs.open(QIODevice::WriteOnly));
    userDirs.write("XDG_PICTURES_DIR=\"" + temporary.filePath(QStringLiteral("Shots")).toUtf8() + "\"\n");
    userDirs.close();
    const QByteArray oldConfig = qgetenv("XDG_CONFIG_HOME");
    const QByteArray oldSettings = qgetenv("BQS_DESKTOP_SETTINGS_FILE");
    qputenv("XDG_CONFIG_HOME", temporary.filePath(QStringLiteral("config")).toUtf8());
    qputenv("BQS_DESKTOP_SETTINGS_FILE", temporary.filePath(QStringLiteral("desktop.ini")).toUtf8());
    const auto restore = qScopeGuard([&] {
        if (oldConfig.isNull()) qunsetenv("XDG_CONFIG_HOME");
        else qputenv("XDG_CONFIG_HOME", oldConfig);
        if (oldSettings.isNull()) qunsetenv("BQS_DESKTOP_SETTINGS_FILE");
        else qputenv("BQS_DESKTOP_SETTINGS_FILE", oldSettings);
    });

    bqs::Compositor compositor;
    compositor.setSocketName(QStringLiteral("bqs-shot-%1").arg(QCoreApplication::applicationPid()).toUtf8());
    bqs::NestedWindow left(&compositor, QStringLiteral("Shot-1"));
    bqs::NestedWindow right(&compositor, QStringLiteral("Shot-2"));
    const QWaylandOutputMode mode({640, 480}, 60000);
    for (int i = 0; i < 2; ++i) {
        auto *window = i == 0 ? &left : &right;
        window->resize(mode.size());
        compositor.addOutput({{QStringLiteral("Shot-%1").arg(i + 1), mode, {i * 640, 0}, 96, true, i == 0},
                              QStringLiteral("Screenshot test"), {}, {mode}, true}, window);
    }
    left.show();
    right.show();
    QVERIFY(QTest::qWaitForWindowExposed(&left));
    QVERIFY(QTest::qWaitForWindowExposed(&right));

    QSignalSpy saved(&compositor, &bqs::Compositor::screenshotSaved);
    QKeyEvent print(QEvent::KeyPress, Qt::Key_Print, Qt::NoModifier);
    compositor.handleKeyPress(&print);
    QKeyEvent release(QEvent::KeyRelease, Qt::Key_Print, Qt::NoModifier);
    compositor.handleKeyRelease(&release);
    QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, 10000);
    const QString path = saved.first().first().toString();
    QVERIFY2(path.startsWith(temporary.filePath(QStringLiteral("Shots"))), qPrintable(path));
    const QImage shot(path);
    QCOMPARE(shot.size(), QSize(1280, 480));
    // The desktop on both displays; the Deskbar at the primary's top right.
    const QColor desktop = compositor.findChild<bqs::shell::Shell *>()->desktopColor();
    QCOMPARE(shot.pixelColor(200, 300), desktop);
    QCOMPARE(shot.pixelColor(840, 300), desktop);
    QVERIFY(shot.pixelColor(630, 5) != desktop);
}

void MultiDisplayTest::subsurfaceTree()
{
    QTemporaryDir temporary;
    const QByteArray oldConfig = qgetenv("XDG_CONFIG_HOME");
    qputenv("XDG_CONFIG_HOME", temporary.path().toUtf8());
    const auto restoreConfig = qScopeGuard([&] {
        if (oldConfig.isNull())
            qunsetenv("XDG_CONFIG_HOME");
        else
            qputenv("XDG_CONFIG_HOME", oldConfig);
    });
    QFile userDirs(temporary.filePath(QStringLiteral("user-dirs.dirs")));
    QVERIFY(userDirs.open(QIODevice::WriteOnly));
    userDirs.write("XDG_PICTURES_DIR=\"" + temporary.path().toUtf8() + "\"\n");
    userDirs.close();

    bqs::Compositor server;
    const QString outputId = QStringLiteral("Subsurface");
    server.setSocketName(QStringLiteral("bqs-subsurface-%1").arg(QCoreApplication::applicationPid()).toUtf8());
    bqs::NestedWindow window(&server, outputId);
    const QWaylandOutputMode mode({640, 480}, 60000);
    window.resize(mode.size());
    server.addOutput({{outputId, mode, {}, 96, true, true}, outputId, {}, {mode}, true}, &window);
    QImage frame;
    connect(&window, &bqs::NestedWindow::frameRendered, this, [&] { frame = readCurrentFrame(); });
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    int sockets[2];
    QCOMPARE(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets), 0);
    wl_client *peer = wl_client_create(server.display(), sockets[0]);
    QVERIFY(peer);
    wl_display *client = wl_display_connect_to_fd(sockets[1]);
    QVERIFY(client);
    const auto disconnectClient = qScopeGuard([&] {
        wl_display_disconnect(client);
        wl_client_destroy(peer);
    });
    const auto dispatch = [&] {
        if (wl_display_flush(client) < 0
            || wl_event_loop_dispatch(wl_display_get_event_loop(server.display()), 0) < 0)
            return false;
        wl_display_flush_clients(server.display());
        pollfd fd{wl_display_get_fd(client), POLLIN, 0};
        return poll(&fd, 1, 0) == 0 || wl_display_dispatch(client) >= 0;
    };

    struct Globals {
        wl_compositor *compositor = nullptr;
        wl_subcompositor *subcompositor = nullptr;
        wl_shm *shm = nullptr;
        wl_seat *seat = nullptr;
        wp_viewporter *viewporter = nullptr;
    } globals;
    static const wl_registry_listener registryListener{
        [](void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t) {
            auto &g = *static_cast<Globals *>(data);
            const QByteArrayView iface(interface);
            if (iface == "wl_compositor")
                g.compositor = static_cast<wl_compositor *>(wl_registry_bind(registry, name, &wl_compositor_interface, 4));
            else if (iface == "wp_viewporter")
                g.viewporter = static_cast<wp_viewporter *>(wl_registry_bind(registry, name, &wp_viewporter_interface, 1));
            else if (iface == "wl_subcompositor")
                g.subcompositor = static_cast<wl_subcompositor *>(wl_registry_bind(registry, name, &wl_subcompositor_interface, 1));
            else if (iface == "wl_shm")
                g.shm = static_cast<wl_shm *>(wl_registry_bind(registry, name, &wl_shm_interface, 1));
            else if (iface == "wl_seat")
                g.seat = static_cast<wl_seat *>(wl_registry_bind(registry, name, &wl_seat_interface, 1));
        },
        [](void *, wl_registry *, uint32_t) {},
    };
    wl_registry_add_listener(wl_display_get_registry(client), &registryListener, &globals);
    QVERIFY(dispatch());
    QVERIFY(globals.compositor && globals.subcompositor && globals.shm && globals.seat);
    auto *pointer = wl_seat_get_pointer(globals.seat);
    struct PointerFocus { wl_surface *surface = nullptr; QPointF position; } focus;
    static const auto pointerListener = [] {
        wl_pointer_listener listener{};
        listener.enter = [](void *data, wl_pointer *, uint32_t, wl_surface *surface, wl_fixed_t x, wl_fixed_t y) {
            *static_cast<PointerFocus *>(data) = {surface, {wl_fixed_to_double(x), wl_fixed_to_double(y)}};
        };
        listener.leave = [](void *, wl_pointer *, uint32_t, wl_surface *) {};
        listener.motion = [](void *, wl_pointer *, uint32_t, wl_fixed_t, wl_fixed_t) {};
        listener.button = [](void *, wl_pointer *, uint32_t, uint32_t, uint32_t, uint32_t) {};
        listener.axis = [](void *, wl_pointer *, uint32_t, uint32_t, wl_fixed_t) {};
        return listener;
    }();
    wl_pointer_add_listener(pointer, &pointerListener, &focus);

    constexpr int extent = 64;
    constexpr int bufferBytes = extent * extent * 4;
    QTemporaryFile pixels;
    QVERIFY(pixels.open());
    QVERIFY(pixels.resize(4 * bufferBytes));
    uchar *mapping = pixels.map(0, pixels.size());
    QVERIFY(mapping);
    auto *pool = wl_shm_create_pool(globals.shm, pixels.handle(), pixels.size());
    const auto colorBuffer = [&](int index, QRgb color) {
        auto *words = reinterpret_cast<QRgb *>(mapping + index * bufferBytes);
        std::fill_n(words, extent * extent, color);
        return wl_shm_pool_create_buffer(pool, index * bufferBytes, extent, extent, extent * 4, WL_SHM_FORMAT_XRGB8888);
    };
    auto *red = colorBuffer(0, qRgb(255, 0, 0));
    auto *green = colorBuffer(1, qRgb(0, 255, 0));
    auto *blue = colorBuffer(2, qRgb(0, 0, 255));
    auto *yellow = colorBuffer(3, qRgb(255, 255, 0));
    const auto submit = [](wl_surface *surface, wl_buffer *buffer) {
        wl_surface_attach(surface, buffer, 0, 0);
        wl_surface_damage_buffer(surface, 0, 0, extent, extent);
        wl_surface_commit(surface);
    };

    auto *root = wl_compositor_create_surface(globals.compositor);
    auto *child = wl_compositor_create_surface(globals.compositor);
    auto *grandchild = wl_compositor_create_surface(globals.compositor);
    submit(root, red);
    QVERIFY(dispatch());
    auto *wm = server.findChild<bqs::wm::WindowManager *>();
    auto *rootResource = wl_client_get_object(peer, wl_proxy_get_id(reinterpret_cast<wl_proxy *>(root)));
    auto *rootSurface = QWaylandSurface::fromResource(rootResource);
    QVERIFY(rootSurface);
    auto *rootView = wm->addUnmanagedSurface(rootSurface, {100, 100});
    QTRY_COMPARE(frame.pixelColor(120, 120), QColor(Qt::red));

    auto *sub = wl_subcompositor_get_subsurface(globals.subcompositor, child, root);
    auto *nested = wl_subcompositor_get_subsurface(globals.subcompositor, grandchild, child);
    wl_subsurface_set_desync(nested);
    wl_subsurface_set_position(sub, 16, 16);
    wl_subsurface_set_position(nested, 32, 32);
    submit(grandchild, blue);
    int callbacks = 0;
    static const wl_callback_listener frameListener{
        [](void *data, wl_callback *callback, uint32_t) {
            ++*static_cast<int *>(data);
            wl_callback_destroy(callback);
        }
    };
    wl_callback_add_listener(wl_surface_frame(child), &frameListener, &callbacks);
    submit(child, green);
    QVERIFY(dispatch());
    QVERIFY(rootView->subsurfaceTree().isEmpty());
    QCOMPARE(callbacks, 0);

    // A request made after the cached child commit belongs to the next commit.
    wl_callback_add_listener(wl_surface_frame(child), &frameListener, &callbacks);
    wl_surface_commit(root);
    QVERIFY(dispatch());
    QTRY_COMPARE(frame.pixelColor(120, 120), QColor(Qt::green));
    QTRY_COMPARE(frame.pixelColor(180, 180), QColor(Qt::blue));
    QVERIFY(dispatch());
    QCOMPARE(callbacks, 1);

    server.handleMouseMove({180, 180});
    QVERIFY(dispatch());
    QCOMPARE(focus.surface, grandchild);
    QCOMPARE(focus.position, QPointF(32, 32));

    auto *empty = wl_compositor_create_region(globals.compositor);
    wl_surface_set_input_region(grandchild, empty);
    wl_region_destroy(empty);
    wl_surface_commit(grandchild);
    QVERIFY(dispatch());
    QCOMPARE(wm->hitTest({170, 170}).view->surface(), rootView->subsurfaceTree().at(2)->surface());
    wl_subsurface_set_desync(sub);
    QVERIFY(dispatch());
    server.handleMouseMove({170, 170});
    QVERIFY(dispatch());
    QCOMPARE(focus.surface, child);
    QCOMPARE(focus.position, QPointF(54, 54));

    auto *childView = rootView->subsurfaceTree().at(1);
    const auto revision = childView->bufferRevision();
    wl_surface_commit(child);
    QVERIFY(dispatch());
    QTRY_VERIFY_WITH_TIMEOUT((dispatch(), callbacks == 2), 1000);
    QCOMPARE(childView->bufferRevision(), revision);

    wl_subsurface_place_below(sub, root);
    wl_subsurface_set_position(sub, 24, 24);
    submit(child, yellow);
    QVERIFY(dispatch());
    QTRY_COMPARE(frame.pixelColor(120, 120), QColor(Qt::yellow));
    QVERIFY(dispatch());
    QCOMPARE(callbacks, 2);

    wl_surface_commit(root);
    QVERIFY(dispatch());
    QTRY_COMPARE(frame.pixelColor(130, 130), QColor(Qt::red));
    QTRY_COMPARE(frame.pixelColor(170, 130), QColor(Qt::yellow));
    QTRY_COMPARE(frame.pixelColor(190, 190), QColor(Qt::blue));

    QSignalSpy saved(&server, &bqs::Compositor::screenshotSaved);
    QKeyEvent print(QEvent::KeyPress, Qt::Key_Print, Qt::NoModifier);
    server.handleKeyPress(&print);
    QTRY_COMPARE(saved.size(), 1);
    const QImage screenshot(saved.first().first().toString());
    QCOMPARE(screenshot.pixelColor(130, 130), QColor(Qt::red));
    QCOMPARE(screenshot.pixelColor(170, 130), QColor(Qt::yellow));
    QCOMPARE(screenshot.pixelColor(190, 190), QColor(Qt::blue));

    // The lower half of the buffer, one to one. Damage past the surface's own
    // 32 rows is where a crop puts it, and only it is repainted.
    QVERIFY(globals.viewporter);
    const auto paint = [&](int index, int top, int rows, QRgb color) {
        std::fill_n(reinterpret_cast<QRgb *>(mapping + index * bufferBytes) + top * extent, rows * extent, color);
    };
    const auto crop = [](wp_viewport *viewport, int y, int height) {
        wp_viewport_set_source(viewport, 0, wl_fixed_from_int(y), wl_fixed_from_int(extent), wl_fixed_from_int(height));
        wp_viewport_set_destination(viewport, extent, height);
    };
    auto *viewport = wp_viewporter_get_viewport(globals.viewporter, grandchild);
    wl_subsurface_set_position(nested, 64, 0);
    crop(viewport, 32, 32);
    wl_surface_commit(grandchild);
    wl_surface_commit(child);
    wl_surface_commit(root);
    QVERIFY(dispatch());
    const QPoint tile(100 + 24 + 64, 100 + 24);
    QTRY_COMPARE(frame.pixelColor(tile + QPoint(5, 5)), QColor(Qt::blue));
    QTRY_VERIFY(frame.pixelColor(tile + QPoint(5, 40)) != QColor(Qt::blue));

    auto *tileView = rootView->subsurfaceTree().at(1);
    QCOMPARE(tileView->unscaledSource(), QRect(0, 32, extent, 32));
    std::copy_n(mapping + 2 * bufferBytes, bufferBytes, mapping + bufferBytes);
    paint(1, 48, 8, qRgb(255, 0, 0));
    paint(1, 0, 8, qRgb(255, 255, 0));
    wl_surface_attach(grandchild, green, 0, 0);
    wl_surface_damage_buffer(grandchild, 0, 48, extent, 8);
    wl_surface_damage_buffer(grandchild, 0, 0, extent, 8);
    wl_surface_commit(grandchild);
    QVERIFY(dispatch());
    QTRY_COMPARE(frame.pixelColor(tile + QPoint(5, 20)), QColor(Qt::red));
    QCOMPARE(frame.pixelColor(tile + QPoint(5, 5)), QColor(Qt::blue));
    QCOMPARE(tileView->currentBufferDamage(), QRegion(0, 48, extent, 8) + QRegion(0, 0, extent, 8));
    QCOMPARE(tileView->currentSurfaceDamage(), QRegion(0, 16, extent, 8));

    // Moving the crop attaches nothing, yet shows what was cropped away.
    const auto tileRevision = tileView->bufferRevision();
    crop(viewport, 0, 32);
    wl_surface_commit(grandchild);
    QVERIFY(dispatch());
    QTRY_COMPARE(frame.pixelColor(tile + QPoint(5, 4)), QColor(Qt::yellow));
    QCOMPARE(frame.pixelColor(tile + QPoint(5, 20)), QColor(Qt::blue));
    QCOMPARE(tileView->bufferRevision(), tileRevision);

    // Surface damage starts at the crop.
    crop(viewport, 32, 32);
    paint(2, 32, 8, qRgb(0, 255, 0));
    paint(2, 48, 8, qRgb(255, 0, 0));
    wl_surface_attach(grandchild, blue, 0, 0);
    wl_surface_damage(grandchild, 0, 0, extent, 8);
    wl_surface_commit(grandchild);
    QVERIFY(dispatch());
    QTRY_COMPARE(frame.pixelColor(tile + QPoint(5, 4)), QColor(Qt::green));
    QCOMPARE(tileView->currentBufferDamage(), QRegion(0, 32, extent, 8));
    wp_viewport_destroy(viewport);

    wl_surface_destroy(root);
    QVERIFY(dispatch());
    QTRY_VERIFY(frame.pixelColor(190, 190) != QColor(Qt::blue));
    wl_subsurface_destroy(nested);
    wl_subsurface_destroy(sub);
    wl_surface_destroy(grandchild);
    wl_surface_destroy(child);
    QVERIFY(dispatch());
}

void MultiDisplayTest::keysReachEveryClientKeyboard_data()
{
    QTest::addColumn<bool>("ownsInput");
    QTest::newRow("nested") << false;
    QTest::newRow("kms") << true;
}

/*
 * A client may bind wl_keyboard more than once. Firefox does: GDK has one and
 * the browser takes another for itself. QtWayland talks to the newest only, so
 * GDK never saw a key and nothing could be typed (seen on the blade).
 */
void MultiDisplayTest::keysReachEveryClientKeyboard()
{
    QFETCH(bool, ownsInput);
    bqs::Compositor compositor;
    bqs::NestedWindow inputWindow(&compositor, QStringLiteral("BQS-1"));
    compositor.setSocketName(QStringLiteral("bqs-keyboards-%1").arg(QCoreApplication::applicationPid()).toUtf8());
    compositor.setOutputSize({640, 480}, 60000);
    compositor.setOwnsInput(ownsInput);
    compositor.initialize();

    int sockets[2];
    QCOMPARE(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets), 0);
    wl_client *peer = wl_client_create(compositor.display(), sockets[0]);
    QVERIFY(peer);
    wl_display *client = wl_display_connect_to_fd(sockets[1]);
    QVERIFY(client);
    const auto disconnectClient = qScopeGuard([&] {
        wl_display_disconnect(client);
        wl_client_destroy(peer);
    });
    // Run queued compositor work too: that is where nested modifiers go out.
    const auto dispatch = [&] {
        for (int i = 0; i < 3; ++i) {
            if (wl_display_flush(client) < 0
                || wl_event_loop_dispatch(wl_display_get_event_loop(compositor.display()), 0) < 0)
                return false;
            QCoreApplication::processEvents();
            wl_display_flush_clients(compositor.display());
            pollfd fd{wl_display_get_fd(client), POLLIN, 0};
            if (poll(&fd, 1, 0) > 0 && wl_display_dispatch(client) < 0)
                return false;
        }
        return true;
    };

    struct Globals {
        wl_compositor *compositor = nullptr;
        wl_seat *seat = nullptr;
    } globals;
    static const wl_registry_listener registryListener{
        [](void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t) {
            auto &g = *static_cast<Globals *>(data);
            const QByteArrayView iface(interface);
            if (iface == "wl_compositor")
                g.compositor = static_cast<wl_compositor *>(wl_registry_bind(registry, name, &wl_compositor_interface, 4));
            else if (iface == "wl_seat")
                g.seat = static_cast<wl_seat *>(wl_registry_bind(registry, name, &wl_seat_interface, 4));
        },
        [](void *, wl_registry *, uint32_t) {},
    };
    wl_registry_add_listener(wl_display_get_registry(client), &registryListener, &globals);
    QVERIFY(dispatch());
    QVERIFY(globals.compositor && globals.seat);

    struct Keyboard {
        wl_keyboard *proxy = nullptr;
        int keymaps = 0, enters = 0, leaves = 0;
        QList<QPair<quint32, quint32>> keys;
        quint32 depressed = 0;
        quint32 depressedAtLastKey = 0;
    };
    static const wl_keyboard_listener keyboardListener{
        [](void *data, wl_keyboard *, uint32_t, int fd, uint32_t) {
            ::close(fd);
            ++static_cast<Keyboard *>(data)->keymaps;
        },
        [](void *data, wl_keyboard *, uint32_t, wl_surface *, wl_array *) { ++static_cast<Keyboard *>(data)->enters; },
        [](void *data, wl_keyboard *, uint32_t, wl_surface *) { ++static_cast<Keyboard *>(data)->leaves; },
        [](void *data, wl_keyboard *, uint32_t, uint32_t, uint32_t key, uint32_t state) {
            auto &keyboard = *static_cast<Keyboard *>(data);
            keyboard.keys.append({key, state});
            keyboard.depressedAtLastKey = keyboard.depressed;
        },
        [](void *data, wl_keyboard *, uint32_t, uint32_t depressed, uint32_t, uint32_t, uint32_t) {
            static_cast<Keyboard *>(data)->depressed = depressed;
        },
        [](void *, wl_keyboard *, int32_t, int32_t) {},
    };
    const auto bind = [&](Keyboard &keyboard) {
        keyboard.proxy = wl_seat_get_keyboard(globals.seat);
        wl_keyboard_add_listener(keyboard.proxy, &keyboardListener, &keyboard);
    };
    const auto key = [&](quint32 evdev, bool pressed) {
        const QEvent::Type type = pressed ? QEvent::KeyPress : QEvent::KeyRelease;
        if (ownsInput) {
            QKeyEvent event(type, Qt::Key_unknown, Qt::NoModifier, evdev + 8, evdev, 0);
            if (pressed)
                compositor.handleKeyPress(&event);
            else
                compositor.handleKeyRelease(&event);
        } else {
            QWindowSystemInterface::handleExtendedKeyEvent(&inputWindow, type, Qt::Key_unknown,
                                                          Qt::NoModifier, evdev + 8, evdev, 0);
            QWindowSystemInterface::flushWindowSystemEvents();
        }
    };
    using Keys = QList<QPair<quint32, quint32>>;
    constexpr quint32 kKeyA = 30, kKeyLeftShift = 42;
    const Keys tapA{{kKeyA, 1}, {kKeyA, 0}};

    Keyboard first, second;
    bind(first);
    bind(second);
    auto *surface = wl_compositor_create_surface(globals.compositor);
    QVERIFY(dispatch());
    auto *serverSurface = QWaylandSurface::fromResource(
            wl_client_get_object(peer, wl_proxy_get_id(reinterpret_cast<wl_proxy *>(surface))));
    QVERIFY(serverSurface);
    QVERIFY(compositor.defaultSeat()->setKeyboardFocus(serverSurface));
    QVERIFY(dispatch());
    for (const Keyboard *keyboard : {&first, &second}) {
        QCOMPARE(keyboard->keymaps, 1);
        QCOMPARE(keyboard->enters, 1);
        QCOMPARE(keyboard->leaves, 0);
    }

    key(kKeyA, true);
    key(kKeyA, false);
    QVERIFY(dispatch());
    QCOMPARE(first.keys, tapA);
    QCOMPARE(second.keys, tapA);

    // Shift has to be known before the letter is, and forgotten after it.
    key(kKeyLeftShift, true);
    key(kKeyA, true);
    QVERIFY(dispatch());
    for (const Keyboard *keyboard : {&first, &second}) {
        QCOMPARE(keyboard->keys.last(), qMakePair(kKeyA, 1u));
        QVERIFY(keyboard->depressedAtLastKey != 0);
    }
    key(kKeyA, false);
    key(kKeyLeftShift, false);
    QVERIFY(dispatch());
    QCOMPARE(first.depressed, 0u);
    QCOMPARE(second.depressed, 0u);

    // A keyboard bound under focus is told so once, and the others not again.
    Keyboard third;
    bind(third);
    QVERIFY(dispatch());
    QCOMPARE(third.enters, 1);
    QCOMPARE(first.enters, 1);
    QCOMPARE(second.enters, 1);
    for (Keyboard *keyboard : {&first, &second, &third})
        keyboard->keys.clear();
    key(kKeyA, true);
    key(kKeyA, false);
    QVERIFY(dispatch());
    for (const Keyboard *keyboard : {&first, &second, &third})
        QCOMPARE(keyboard->keys, tapA);

    // The newest is the one QtWayland talks to; the rest must outlive it.
    wl_keyboard_release(third.proxy);
    QVERIFY(dispatch());
    for (Keyboard *keyboard : {&first, &second})
        keyboard->keys.clear();
    key(kKeyLeftShift, true);
    key(kKeyA, true);
    QVERIFY(dispatch());
    for (const Keyboard *keyboard : {&first, &second}) {
        QCOMPARE(keyboard->keys, (Keys{{kKeyLeftShift, 1}, {kKeyA, 1}}));
        QVERIFY(keyboard->depressedAtLastKey != 0);
    }
    key(kKeyA, false);
    key(kKeyLeftShift, false);

    QVERIFY(compositor.defaultSeat()->setKeyboardFocus(nullptr));
    QVERIFY(dispatch());
    for (Keyboard *keyboard : {&first, &second}) {
        QCOMPARE(keyboard->enters, 1);
        QCOMPARE(keyboard->leaves, 1);
        keyboard->keys.clear();
    }
    key(kKeyA, true);
    key(kKeyA, false);
    QVERIFY(dispatch());
    QVERIFY(first.keys.isEmpty());
    QVERIFY(second.keys.isEmpty());

    wl_keyboard_release(first.proxy);
    wl_keyboard_release(second.proxy);
    wl_surface_destroy(surface);
    QVERIFY(dispatch());
}

/*
 * GTK 3 sets the selection twice for one copy, with the same source. QtWayland
 * cancelled that source as if another had replaced it, GTK destroyed it, and
 * what NetSurf or Firefox had copied was gone before it could be pasted.
 */
void MultiDisplayTest::copyOutlivesRepeatedSetSelection()
{
    bqs::Compositor compositor;
    compositor.setSocketName(QStringLiteral("bqs-selection-%1").arg(QCoreApplication::applicationPid()).toUtf8());
    compositor.setOutputSize({640, 480}, 60000);
    compositor.initialize();
    ClipboardClient copying(&compositor), pasting(&compositor);
    const auto dispatch = [&] { return dispatchClients(&compositor, {&copying, &pasting}); };
    QVERIFY(copying.connect() && pasting.connect() && dispatch());
    QVERIFY(copying.setUp() && pasting.setUp() && dispatch());
    const auto paste = [&] { return pasting.paste(kTextType, dispatch); };

    // The copy as GTK 3 makes it, both requests in one go.
    ClipboardClient::Source first("first");
    QVERIFY(copying.focus() && dispatch());
    copying.offer(&first, {kTextType});
    copying.copy(first);
    wl_data_source_offer(first.proxy, "SAVE_TARGETS");
    copying.copy(first);
    QVERIFY(dispatch());
    QCOMPARE(first.cancelled, 0);
    QVERIFY(pasting.focus() && dispatch());
    QCOMPARE(paste(), "first");
    QCOMPARE(paste(), "first");

    // Again much later, and what does change must still count.
    QVERIFY(copying.focus() && dispatch());
    copying.copy(first);
    QVERIFY(dispatch());
    QCOMPARE(first.cancelled, 0);
    ClipboardClient::Source second("second");
    copying.offer(&second, {kTextType});
    copying.copy(second);
    QVERIFY(dispatch());
    QCOMPARE(first.cancelled, 1);
    QCOMPARE(second.cancelled, 0);
    QVERIFY(pasting.focus() && dispatch());
    QCOMPARE(paste(), "second");

    // Whoever has the keyboard learns that the source is gone.
    wl_data_source_destroy(second.proxy);
    QVERIFY(dispatch());
    QVERIFY(!pasting.devices[0].selection);
    ClipboardClient::Source third("third");
    copying.offer(&third, {kTextType});
    copying.copy(third);
    copying.copy(third);
    QVERIFY(dispatch());
    QCOMPARE(third.cancelled, 0);
    QCOMPARE(paste(), "third");

    // Every data device of the client, also one it makes only now.
    pasting.addDevice();
    QVERIFY(dispatch());
    QVERIFY(pasting.devices[0].selection && pasting.devices[1].selection);
    QVERIFY(copying.focus() && dispatch() && pasting.focus() && dispatch());
    QVERIFY(pasting.devices[0].selection != pasting.devices[1].selection);

    // Cleared behind its back: it is told when it gets the keyboard again.
    QVERIFY(copying.focus() && dispatch());
    wl_data_device_set_selection(copying.devices[0].proxy, nullptr, 0);
    QVERIFY(dispatch());
    QCOMPARE(third.cancelled, 1);
    QVERIFY(pasting.devices[0].selection);
    QVERIFY(pasting.focus() && dispatch());
    QVERIFY(!pasting.devices[0].selection && !pasting.devices[1].selection);
}

void MultiDisplayTest::dragBetweenClients_data()
{
    QTest::addColumn<int>("sourceVersion");
    QTest::addColumn<int>("targetVersion");
    QTest::newRow("actions") << 3 << 3;
    QTest::newRow("old source") << 1 << 3;
    QTest::newRow("old target") << 3 << 1;
    QTest::newRow("both old") << 1 << 1;
}

//! Press in one window, release over another, with everything the two are told on the way.
void MultiDisplayTest::dragBetweenClients()
{
    QFETCH(int, sourceVersion);
    QFETCH(int, targetVersion);
    const bool sourceActs = sourceVersion >= 3, targetActs = targetVersion >= 3;
    NestedDesktop desktop;
    bqs::Compositor &compositor = desktop.compositor;
    compositor.initialize();
    ClipboardClient source(&compositor, sourceVersion), target(&compositor, targetVersion);
    const auto dispatch = [&] { return dispatchClients(&compositor, {&source, &target}); };
    QVERIFY(source.connect() && target.connect() && dispatch());
    QVERIFY(source.setUp() && target.setUp() && dispatch());
    source.map(Qt::red);
    target.map(Qt::blue);
    const auto windows = [&] { return compositor.findChild<bqs::wm::WindowManager *>()->windowsInCreationOrder(); };
    QTRY_COMPARE(dispatch() ? windows().size() : 0, 2);
    bqs::wm::Window *from = windows().at(0), *to = windows().at(1);
    from->setPosition({40, 60});
    to->setPosition({340, 60});
    // Or the first frame finds a place for them.
    from->markPlaced();
    to->markPlaced();
    const QPoint start = from->clientRect().topLeft() + QPoint(20, 20), end = to->clientRect().topLeft();
    const QPoint desk(300, 400);
    auto &events = target.devices[0].events;
    const auto begin = [&](ClipboardClient::Source &what, uint actions) {
        source.offer(&what, {kTextType, "image/x-test"}, actions);
        compositor.handleMousePress(start, Qt::LeftButton);
        source.startDrag(what);
        events.clear();
        return dispatch() && what.cancelled == 0;
    };
    const auto release = [&](const QPoint &position) {
        compositor.handleMouseRelease(position, Qt::LeftButton, Qt::NoButton);
        return dispatch();
    };
    const auto key = [&](QEvent::Type type, Qt::Key key, Qt::KeyboardModifiers modifiers = {}) {
        QKeyEvent event(type, key, modifiers, key == Qt::Key_Escape ? 9 : 50, 0, 0);
        type == QEvent::KeyPress ? compositor.handleKeyPress(&event) : compositor.handleKeyRelease(&event);
        return dispatch();
    };
    constexpr uint copy = bqs::CopyAction, move = bqs::MoveAction, ask = bqs::AskAction;

    // The whole way: the source hears what the target thinks, and the target gets the data.
    ClipboardClient::Source tab("tab");
    QVERIFY(begin(tab, copy | move));
    QCOMPARE(source.pointerEvents, (QStringList{"enter", "press", "leave"}));
    QVERIFY(events.isEmpty());
    compositor.handleMouseMove(end + QPoint(10, 20));
    compositor.handleMouseMove(end + QPoint(11, 21));
    QVERIFY(dispatch());
    QCOMPARE(events, (QStringList{"enter 10,20", "motion 10,20", "motion 11,21"}));
    QCOMPARE(target.devices[0].types[target.devices[0].drag], (QStringList{kTextType, "image/x-test"}));
    QVERIFY(tab.events.isEmpty());
    target.answerDrag(kTextType, copy | move, move);
    QVERIFY(dispatch());
    // Who knows no actions copies.
    const uint agreed = sourceActs && targetActs ? move : copy;
    QCOMPARE(tab.events, sourceActs ? QStringList({QString("target ") + kTextType, QString("action %1").arg(agreed)})
                                    : QStringList({QString("target ") + kTextType}));
    QCOMPARE(target.dragAction, targetActs ? agreed : 0);
    tab.events.clear();
    if (sourceActs && targetActs) {
        QVERIFY(key(QEvent::KeyPress, Qt::Key_Control));
        QCOMPARE(target.dragAction, copy);
        QVERIFY(key(QEvent::KeyRelease, Qt::Key_Control, Qt::ControlModifier));
        QCOMPARE(target.dragAction, move);
        QCOMPARE(tab.events, (QStringList{"action 1", "action 2"}));
        tab.events.clear();
    }
    QVERIFY(release(end + QPoint(11, 21)));
    QCOMPARE(events.mid(events.size() - 2), (QStringList{"drop", "leave"}));
    QCOMPARE(tab.events, sourceActs ? QStringList{"dropped"} : QStringList());
    QCOMPARE(target.receive(target.devices[0].drag, kTextType, dispatch), "tab");
    target.finishDrag();
    QVERIFY(dispatch());
    QCOMPARE(tab.events, sourceActs ? (QStringList{"dropped", "finished"}) : QStringList());
    QCOMPARE(tab.cancelled, 0);
    QCOMPARE(target.devices[0].selection, nullptr);
    // The pointer is the target's again, and nobody has seen the button go up.
    QVERIFY(target.pointerEvents.contains("enter"));
    QVERIFY(!source.pointerEvents.contains("release") && !target.pointerEvents.contains("release"));

    // In and out again: the source learns that nobody takes it any more. Then dropped on the desktop.
    ClipboardClient::Source lost("lost");
    QVERIFY(begin(lost, copy));
    compositor.handleMouseMove(end + QPoint(5, 5));
    QVERIFY(dispatch());
    target.answerDrag(kTextType, copy, copy);
    QVERIFY(dispatch());
    wl_data_offer *left = target.devices[0].drag;
    compositor.handleMouseMove(desk);
    QVERIFY(dispatch());
    QCOMPARE(events.value(events.size() - 1), "leave");
    QCOMPARE(lost.events.mid(sourceActs ? 2 : 1), sourceActs ? (QStringList{"target ", "action 0"}) : QStringList{"target "});
    QCOMPARE(target.receive(left, kTextType, dispatch), "");
    QVERIFY(release(desk));
    QCOMPARE(lost.cancelled, 1);

    // Over a window that does not want it.
    ClipboardClient::Source unwanted("unwanted");
    QVERIFY(begin(unwanted, copy));
    compositor.handleMouseMove(end + QPoint(5, 5));
    QVERIFY(dispatch() && release(end + QPoint(5, 5)));
    QCOMPARE(unwanted.cancelled, 1);
    QVERIFY(!events.contains("drop"));

    // Escape ends it, and the button that is still down is nobody's.
    ClipboardClient::Source escaped("escaped");
    QVERIFY(begin(escaped, copy));
    compositor.handleMouseMove(end + QPoint(5, 5));
    QVERIFY(dispatch());
    target.answerDrag(kTextType, copy, copy);
    QVERIFY(dispatch() && key(QEvent::KeyPress, Qt::Key_Escape) && key(QEvent::KeyRelease, Qt::Key_Escape));
    QCOMPARE(escaped.cancelled, 1);
    QCOMPARE(events.value(events.size() - 1), "leave");
    source.pointerEvents.clear();
    target.pointerEvents.clear();
    QVERIFY(release(end + QPoint(5, 5)));
    QVERIFY(!target.pointerEvents.contains("release"));
    QVERIFY(!events.contains("drop"));

    // The source goes away in the middle of it.
    ClipboardClient::Source gone("gone");
    QVERIFY(begin(gone, copy));
    compositor.handleMouseMove(end + QPoint(5, 5));
    QVERIFY(dispatch());
    wl_data_source_destroy(gone.proxy);
    QVERIFY(dispatch());
    QCOMPARE(events.value(events.size() - 1), "leave");
    QVERIFY(release(end + QPoint(5, 5)));

    if (sourceActs && targetActs) {
        // Shift asks for a move, and gets it although the target prefers a copy and repeats that after the drop.
        ClipboardClient::Source moved("moved");
        QVERIFY(begin(moved, copy | move));
        compositor.handleMouseMove(end + QPoint(5, 5));
        QVERIFY(dispatch());
        target.answerDrag(kTextType, copy | move, copy);
        QVERIFY(dispatch() && key(QEvent::KeyPress, Qt::Key_Shift) && release(end + QPoint(5, 5)));
        target.answerDrag(kTextType, copy | move, copy);
        QVERIFY(dispatch() && key(QEvent::KeyRelease, Qt::Key_Shift, Qt::ShiftModifier));
        target.finishDrag();
        QVERIFY(dispatch());
        QCOMPARE(target.dragAction, move);
        QCOMPARE(moved.events.mid(moved.events.size() - 3), (QStringList{"action 2", "dropped", "finished"}));

        // "Ask": the user decides after the drop.
        ClipboardClient::Source asked("asked");
        QVERIFY(begin(asked, copy | move | ask));
        compositor.handleMouseMove(end + QPoint(5, 5));
        QVERIFY(dispatch());
        target.answerDrag(kTextType, copy | move | ask, ask);
        QVERIFY(dispatch() && release(end + QPoint(5, 5)));
        QCOMPARE(target.dragAction, ask);
        target.answerDrag(kTextType, copy | move, move);
        target.finishDrag();
        QVERIFY(dispatch());
        QCOMPARE(asked.events.mid(asked.events.size() - 3), (QStringList{"dropped", "action 2", "finished"}));

        // Or against it.
        ClipboardClient::Source dismissed("dismissed");
        QVERIFY(begin(dismissed, copy | ask));
        compositor.handleMouseMove(end + QPoint(5, 5));
        QVERIFY(dispatch());
        target.answerDrag(kTextType, copy | ask, ask);
        QVERIFY(dispatch() && release(end + QPoint(5, 5)));
        wl_data_offer_destroy(target.devices[0].drag);
        QVERIFY(dispatch());
        QCOMPARE(dismissed.cancelled, 1);
        QVERIFY(!dismissed.events.contains("finished"));
    }

    // Without the button there is nothing to drag with.
    ClipboardClient::Source refused("refused");
    source.offer(&refused, {kTextType}, copy);
    source.startDrag(refused);
    QVERIFY(dispatch());
    QCOMPARE(refused.cancelled, 1);
    compositor.handleMouseMove(end + QPoint(5, 5));
    target.pointerEvents.clear();
    compositor.handleMousePress(end + QPoint(5, 5), Qt::LeftButton);
    QVERIFY(release(end + QPoint(5, 5)));
    QCOMPARE(target.pointerEvents.mid(target.pointerEvents.size() - 2), (QStringList{"press", "release"}));

    // B.QS exits while a target still has the data to come.
    ClipboardClient::Source unfinished("unfinished");
    QVERIFY(begin(unfinished, copy));
    compositor.handleMouseMove(end + QPoint(5, 5));
    QVERIFY(dispatch());
    target.answerDrag(kTextType, copy, copy);
    QVERIFY(dispatch() && release(end + QPoint(5, 5)));
}

/*
 * X11 and Wayland applications share the clipboard, whatever the size of the
 * data, and X11 ones may look at it only while one of them has the keyboard.
 */
void MultiDisplayTest::clipboardCrossesToX11()
{
    if (!X11Desktop::isPossible())
        QSKIP("Needs Xwayland");
    X11Desktop desktop;
    bqs::Compositor &compositor = desktop.compositor;
    QTRY_VERIFY_WITH_TIMEOUT(desktop.hasX11(), 20000);

    ClipboardClient wayland(&compositor);
    X11Client x11(desktop.server->display());
    QVERIFY(x11.isConnected());
    const auto dispatch = [&] {
        x11.dispatch();
        return dispatchClients(&compositor, {&wayland});
    };
    QVERIFY(wayland.connect() && dispatch());
    QVERIFY(wayland.setUp() && dispatch());
    x11.map();
    QTRY_VERIFY(dispatch() && desktop.x11HasKeyboard());
    QWaylandSurface *x11Surface = compositor.defaultSeat()->keyboardFocus();

    // Large enough for pieces both ways, and for neither end to be regular.
    QByteArray large;
    while (large.size() < 300000)
        large += "line " + QByteArray::number(large.size()) + '\n';
    const QByteArray text = QStringLiteral("caf\u00e9 \u2713").toUtf8();

    // Each is told that it was cancelled when the next one takes over.
    std::deque<ClipboardClient::Source> sources;
    for (const QByteArray &data : {text, large, QByteArray(65536, 'x'), QByteArray()}) {
        ClipboardClient::Source &source = sources.emplace_back(data);
        wayland.offer(&source, {kTextType, "image/x-test"});
        wayland.copy(source);
        QTRY_VERIFY(dispatch() && x11.convert("TARGETS", dispatch).contains(x11.atomBytes("image/x-test")));
        QVERIFY(x11.convert("TARGETS", dispatch).contains(x11.atomBytes("UTF8_STRING")));
        QCOMPARE(x11.convert("UTF8_STRING", dispatch), data);
        QCOMPARE(x11.convert("image/x-test", dispatch), data);
        QCOMPARE(x11.convert("image/x-other", dispatch), "refused");
    }
    ClipboardClient::Source latin("caf\u00e9");
    wayland.offer(&latin, {kTextType});
    wayland.copy(latin);
    QTRY_COMPARE(x11.convert("STRING", dispatch), "caf\xe9");

    for (const auto &source : sources)
        QCOMPARE(source.cancelled, 1);

    // The keyboard goes to a Wayland client, and with it the right to look.
    QVERIFY(wayland.focus() && dispatch());
    QCOMPARE(x11.convert("UTF8_STRING", dispatch), "refused");
    QCOMPARE(x11.convert("TARGETS", dispatch), "refused");

    for (const QByteArray &data : {text, large, QByteArray(65536, 'x')}) {
        x11.copy({{"UTF8_STRING", data}, {"image/x-test", data}});
        const auto offered = [&] {
            return dispatch() && wayland.types().contains(QStringLiteral("image/x-test"))
                    && wayland.types().contains(QLatin1String(kTextType));
        };
        QTRY_VERIFY(offered());
        QCOMPARE(wayland.paste(kTextType, dispatch), data);
        QCOMPARE(wayland.paste("image/x-test", dispatch), data);
        x11.copy({});
        QTRY_VERIFY(dispatch() && !wayland.devices[0].selection);
    }
    QCOMPARE(latin.cancelled, 1);
    x11.copy({{"STRING", "caf\xe9"}});
    QTRY_VERIFY(dispatch() && wayland.devices[0].selection);
    QCOMPARE(wayland.paste(kTextType, dispatch), "caf\u00e9");

    // Both at once: the later one wins, and B.QS does not copy from itself.
    ClipboardClient::Source winner("winner");
    wayland.offer(&winner, {kTextType});
    x11.copy({{"UTF8_STRING", "loser"}});
    x11.sync();
    wayland.copy(winner);
    QVERIFY(compositor.defaultSeat()->setKeyboardFocus(x11Surface));
    for (int i = 0; i < 50; ++i) {
        QVERIFY(dispatch());
        QTest::qWait(2);
    }
    QCOMPARE(winner.cancelled, 0);
    QCOMPARE(x11.convert("UTF8_STRING", dispatch), "winner");
}

//! What is marked is a selection of its own, with the rules of the clipboard.
void MultiDisplayTest::middleClickPastesWhatIsMarked()
{
    if (!X11Desktop::isPossible())
        QSKIP("Needs Xwayland");
    X11Desktop desktop;
    QTRY_VERIFY_WITH_TIMEOUT(desktop.hasX11(), 20000);
    ClipboardClient marking(&desktop.compositor), pasting(&desktop.compositor);
    X11Client x11(desktop.server->display());
    QVERIFY(x11.isConnected());
    const auto dispatch = [&] {
        x11.dispatch();
        return dispatchClients(&desktop.compositor, {&marking, &pasting});
    };
    QVERIFY(marking.connect() && pasting.connect() && dispatch());
    QVERIFY(marking.setUp() && pasting.setUp() && dispatch());
    x11.map();
    QTRY_VERIFY(dispatch() && desktop.x11HasKeyboard());
    QWaylandSurface *x11Surface = desktop.compositor.defaultSeat()->keyboardFocus();
    const auto x11Paste = [&](const char *selection) { return x11.convert("UTF8_STRING", dispatch, selection); };

    ClipboardClient::Source copied("copied"), marked("marked");
    marking.offer(&copied, {kTextType});
    marking.copy(copied);
    marking.mark(&marked);
    QTRY_COMPARE(x11Paste("PRIMARY"), "marked");
    QCOMPARE(x11Paste("CLIPBOARD"), "copied");
    QVERIFY(!pasting.marked);
    QVERIFY(pasting.focus() && dispatch());
    QCOMPARE(pasting.pasteMarked(dispatch), "marked");
    QCOMPARE(pasting.paste(kTextType, dispatch), "copied");
    QCOMPARE(x11Paste("PRIMARY"), "refused");

    x11.copy({{"UTF8_STRING", "marked in X11"}}, "PRIMARY");
    QTRY_VERIFY(dispatch() && marked.cancelled == 1);
    QCOMPARE(pasting.pasteMarked(dispatch), "marked in X11");
    QCOMPARE(pasting.paste(kTextType, dispatch), "copied");
    QCOMPARE(copied.cancelled, 0);
    x11.copy({}, "PRIMARY");
    QTRY_VERIFY(dispatch() && !pasting.marked);

    ClipboardClient::Source again("again");
    marking.mark(&again);
    QVERIFY(desktop.compositor.defaultSeat()->setKeyboardFocus(x11Surface));
    QTRY_COMPARE(x11Paste("PRIMARY"), "again");
}

/*
 * On KMS B.QS reads evdev itself and knows only scan codes. The shell must
 * still see letters, capitals and modifiers, or the launcher cannot be
 * searched and Super+D does nothing (both seen on the blade).
 */
/*
 * Drags cross between X11 and Wayland windows, either way, and an X11 client
 * finds the X11 window that B.QS shows at the pointer, whatever the server's order.
 */
void MultiDisplayTest::dragCrossesToX11()
{
    if (!X11Desktop::isPossible())
        QSKIP("Needs Xwayland");
    X11Desktop desktop;
    bqs::Compositor &compositor = desktop.compositor;
    QTRY_VERIFY_WITH_TIMEOUT(desktop.hasX11(), 20000);
    ClipboardClient wayland(&compositor);
    auto x11 = std::make_unique<X11Client>(desktop.server->display());
    auto other = std::make_unique<X11Client>(desktop.server->display());
    QVERIFY(x11->isConnected() && other->isConnected());
    const auto dispatch = [&] {
        x11->dispatch();
        if (other)
            other->dispatch();
        return dispatchClients(&compositor, {&wayland});
    };
    QVERIFY(wayland.connect() && dispatch());
    QVERIFY(wayland.setUp() && dispatch());

    auto *manager = compositor.findChild<bqs::wm::WindowManager *>();
    QList<bqs::wm::Window *> windows;
    const auto isNew = [&] { return dispatch() && manager->windowsInCreationOrder().size() > windows.size(); };
    const auto place = [&](const QPoint &position) {
        windows = manager->windowsInCreationOrder();
        windows.last()->setPosition(position);
        windows.last()->markPlaced();
    };
    wayland.map(Qt::blue);
    QTRY_VERIFY(isNew());
    place({40, 60});
    x11->acceptDrops();
    x11->map();
    QTRY_VERIFY(isNew());
    place({340, 60});
    other->acceptDrops();
    other->map();
    QTRY_VERIFY(isNew());
    place({340, 260});
    const auto settle = [&] {
        for (int i = 0; i < 25 && dispatch(); ++i)
            QTest::qWait(2);
        return dispatch();
    };
    QVERIFY(settle());
    const QPoint inWayland = windows[0]->clientRect().topLeft() + QPoint(20, 20);
    const QPoint inX11 = windows[1]->clientRect().topLeft() + QPoint(30, 40);
    const QPoint inOther = windows[2]->clientRect().topLeft() + QPoint(30, 40);
    const QPoint desk(300, 420);
    const auto at = [](const QPoint &position, const char *action) {
        return QStringLiteral("at %1,%2 %3").arg(position.x()).arg(position.y()).arg(QLatin1String(action));
    };
    const auto key = [&](QEvent::Type type, Qt::Key key, Qt::KeyboardModifiers modifiers = {}) {
        QKeyEvent event(type, key, modifiers, 50, 0, 0);
        type == QEvent::KeyPress ? compositor.handleKeyPress(&event) : compositor.handleKeyRelease(&event);
    };
    constexpr uint copy = bqs::CopyAction, move = bqs::MoveAction;
    const QByteArray copies = "XdndActionCopy", moves = "XdndActionMove";
    QByteArray large;
    while (large.size() < 200000)
        large += "line " + QByteArray::number(large.size()) + '\n';

    // From Wayland to X11.
    const auto begin = [&](ClipboardClient::Source &what, uint actions) {
        wayland.offer(&what, {kTextType, "image/x-test"}, actions);
        compositor.handleMousePress(inWayland, Qt::LeftButton);
        wayland.startDrag(what);
        x11->dragEvents.clear();
        return dispatch() && what.cancelled == 0;
    };
    const auto release = [&](const QPoint &position) {
        compositor.handleMouseRelease(position, Qt::LeftButton, Qt::NoButton);
        return dispatch();
    };
    const auto dropped = [&](const char *type) { return x11->convert(type, dispatch, "XdndSelection"); };
    for (const QByteArray &data : {QByteArray("small"), large}) {
        ClipboardClient::Source what(data);
        x11->answer = copies;
        QVERIFY(begin(what, copy | move));
        QCOMPARE(dropped("UTF8_STRING"), "refused");
        compositor.handleMouseMove(inX11);
        QTRY_VERIFY(dispatch() && what.events.contains("action 1"));
        QCOMPARE(x11->dragEvents, (QStringList{"enter", at(inX11, "Copy")}));
        QCOMPARE(what.events.value(0), QString("target ") + kTextType);
        QCOMPARE(x11->dragActions, (QByteArrayList{"Copy", "Move"}));
        QVERIFY(dropped("TARGETS").contains(x11->atomBytes("image/x-test")));
        QVERIFY(release(inX11 + QPoint(1, 1)));
        QTRY_COMPARE(dispatch() ? x11->dragEvents.value(x11->dragEvents.size() - 1) : QString(), "drop");
        QCOMPARE(x11->dragEvents.value(x11->dragEvents.size() - 2), at(inX11 + QPoint(1, 1), "Copy"));
        QCOMPARE(dropped("UTF8_STRING"), data);
        QCOMPARE(what.events.value(what.events.size() - 1), "dropped");
        x11->finishDrop(copies);
        QTRY_COMPARE(dispatch() ? what.events.value(what.events.size() - 1) : QString(), "finished");
        QTRY_COMPARE(dropped("UTF8_STRING"), "refused");
    }

    // Shift asks for a move. The original only goes if that is what became of it.
    for (const QByteArray &done : {moves, copies, QByteArray()}) {
        ClipboardClient::Source what("moved");
        x11->answer = moves;
        QVERIFY(begin(what, copy | move));
        compositor.handleMouseMove(inX11);
        QTRY_VERIFY(dispatch() && what.events.contains("action 2"));
        key(QEvent::KeyPress, Qt::Key_Shift);
        QTRY_VERIFY(dispatch() && x11->dragEvents.contains(at(inX11, "Move")));
        QCOMPARE(x11->dragActions, QByteArrayList{"Move"});
        QVERIFY(release(inX11));
        key(QEvent::KeyRelease, Qt::Key_Shift, Qt::ShiftModifier);
        QTRY_VERIFY(dispatch() && x11->dragEvents.contains("drop"));
        x11->finishDrop(done);
        if (done == moves)
            QTRY_VERIFY(dispatch() && what.events.contains("finished"));
        else
            QTRY_COMPARE(dispatch() ? what.cancelled : 0, 1);
    }

    // Past it, to one that does not want it, and to the desktop.
    x11->answer = copies;
    for (const QPoint &end : {inOther, desk}) {
        ClipboardClient::Source what("lost");
        QVERIFY(begin(what, copy));
        compositor.handleMouseMove(inX11);
        QTRY_VERIFY(dispatch() && what.events.contains("action 1"));
        compositor.handleMouseMove(end);
        QTRY_VERIFY(dispatch() && x11->dragEvents.contains("leave"));
        QVERIFY(settle() && release(end));
        QCOMPARE(what.cancelled, 1);
        QCOMPARE(dropped("UTF8_STRING"), "refused");
        QVERIFY(!other->dragEvents.contains("drop"));
    }

    // From X11 to Wayland. \a take is what the Wayland client makes of it.
    auto &events = wayland.devices[0].events;
    const QMap<QByteArray, QByteArray> data{{"UTF8_STRING", large}, {"image/x-test", "image"}, {"DELETE", {}},
                                            {"image/x-more", "more"}, {"text/uri-list", "file:///"}};
    const auto beginX11 = [&](const QPoint &end, const QByteArray &action) {
        events.clear();
        wayland.pointerEvents.clear();
        compositor.handleMousePress(inX11, Qt::LeftButton);
        x11->startDrag(data);
        if (!settle())
            return false;
        compositor.handleMouseMove(end);
        if (!settle())
            return false;
        x11->moveDrag(end, action);
        return settle();
    };
    const auto releaseX11 = [&](const QPoint &position) {
        const bool done = release(position);
        x11->dropDrag();
        return done && dispatch();
    };
    for (const uint action : {copy, move}) {
        const char *name = action == copy ? "Copy" : "Move";
        QVERIFY(beginX11(inWayland, action == copy ? copies : moves));
        QCOMPARE(events.value(0), "enter 20,20");
        QCOMPARE(wayland.devices[0].types[wayland.devices[0].drag].size(), 5);
        QCOMPARE(x11->dragEvents.value(0), "no");
        wayland.answerDrag(kTextType, copy | move, copy);
        QTRY_COMPARE(dispatch() ? x11->dragEvents.value(x11->dragEvents.size() - 1) : QString(), name);
        QCOMPARE(wayland.dragAction, action);
        QCOMPARE(wayland.sourceActions, copy | move);
        QVERIFY(release(inWayland));
        // Until the X11 client drops it, a drag is over the window, and no pointer.
        QVERIFY(settle() && !events.contains("drop") && !wayland.pointerEvents.contains("enter"));
        x11->dropDrag();
        QTRY_VERIFY(dispatch() && events.contains("drop"));
        QTRY_VERIFY(dispatch() && wayland.pointerEvents.contains("enter"));
        QCOMPARE(wayland.receive(wayland.devices[0].drag, kTextType, dispatch), large);
        QCOMPARE(wayland.receive(wayland.devices[0].drag, "image/x-more", dispatch), "more");
        QVERIFY(!x11->dragEvents.contains("delete"));
        wayland.finishDrag();
        QTRY_COMPARE(dispatch() ? x11->dragEvents.value(x11->dragEvents.size() - 1) : QString(),
                     QStringLiteral("finished ") + name);
        QCOMPARE(x11->dragEvents.contains("delete"), action == move);
    }

    // The Wayland client does not want it, or not after all, or there is none.
    QVERIFY(beginX11(inWayland, copies) && releaseX11(inWayland));
    QTRY_COMPARE(dispatch() ? events.value(events.size() - 1) : QString(), "leave");
    QVERIFY(!events.contains("drop"));
    QTRY_VERIFY(dispatch() && wayland.pointerEvents.contains("enter"));
    QVERIFY(beginX11(inWayland, copies));
    wayland.answerDrag(kTextType, copy, copy);
    QTRY_VERIFY(dispatch() && x11->dragEvents.contains("Copy"));
    QVERIFY(releaseX11(inWayland));
    QTRY_VERIFY(dispatch() && events.contains("drop"));
    wl_data_offer_destroy(wayland.devices[0].drag);
    QTRY_COMPARE(dispatch() ? x11->dragEvents.value(x11->dragEvents.size() - 1) : QString(), "failed");
    QVERIFY(beginX11(desk, copies) && releaseX11(desk));
    QCOMPARE(x11->dragEvents, QStringList{"no"});
    QVERIFY(events.isEmpty());

    // It gives up, with the button still down: the pointer is free as soon as that is up.
    QVERIFY(beginX11(inWayland, copies));
    x11->leaveDrag();
    QTRY_COMPARE(dispatch() ? events.value(events.size() - 1) : QString(), "leave");
    QVERIFY(release(inWayland));
    QVERIFY(wayland.pointerEvents.contains("enter"));
    x11->dropDrag();

    // It forgets about it: B.QS does not wait for ever, and answers who comes late.
    QVERIFY(beginX11(inWayland, copies) && release(inWayland));
    QTRY_COMPARE(dispatch() ? events.value(events.size() - 1) : QString(), "leave");
    QTRY_VERIFY(dispatch() && wayland.pointerEvents.contains("enter"));
    x11->dragEvents.clear();
    x11->moveDrag(desk, copies);
    x11->dropDrag();
    QVERIFY(settle());

    // Between X11 windows B.QS only sees to it that the one it shows is found.
    windows[2]->setPosition(windows[1]->clientRect().topLeft());
    QVERIFY(settle());
    const QPoint inBoth = windows[1]->clientRect().topLeft() + QPoint(100, 50);
    for (bqs::wm::Window *top : {windows[1], windows[2], windows[1]}) {
        manager->raise(top);
        compositor.handleMousePress(inBoth, Qt::LeftButton);
        X11Client &client = top == windows[1] ? *x11 : *other;
        client.startDrag(data);
        QVERIFY(settle());
        compositor.handleMouseMove(inBoth + QPoint(5, 5));
        QVERIFY(settle());
        client.moveDrag(inBoth + QPoint(5, 5), copies);
        QVERIFY(client.isOver(client));
        QVERIFY(settle() && release(inBoth + QPoint(5, 5)));
        client.dropDrag();
        QVERIFY(settle() && events.value(events.size() - 1) == "leave");
    }

    // A client goes away: the target after the drop, the source before it.
    other.reset();
    QVERIFY(settle());
    ClipboardClient::Source orphan("orphan");
    QVERIFY(begin(orphan, copy));
    compositor.handleMouseMove(inX11);
    QTRY_VERIFY(dispatch() && orphan.events.contains("action 1"));
    QVERIFY(release(inX11));
    QTRY_VERIFY(dispatch() && x11->dragEvents.contains("drop"));
    x11 = std::make_unique<X11Client>(desktop.server->display());
    QTRY_COMPARE(dispatch() ? orphan.cancelled : 0, 1);
    x11->map();
    windows = manager->windowsInCreationOrder();
    QTRY_VERIFY(isNew());
    place({340, 60});
    QVERIFY(settle());
    QVERIFY(beginX11(inWayland, copies));
    QCOMPARE(events.value(0), "enter 20,20");
    x11 = std::make_unique<X11Client>(desktop.server->display());
    QTRY_COMPARE(dispatch() ? events.value(events.size() - 1) : QString(), "leave");
    QVERIFY(release(inWayland));

    // B.QS exits while a Wayland client still has the data to come.
    x11->map();
    windows = manager->windowsInCreationOrder();
    QTRY_VERIFY(isNew());
    place({340, 60});
    QVERIFY(settle());
    QVERIFY(beginX11(inWayland, copies));
    wayland.answerDrag(kTextType, copy, copy);
    QTRY_VERIFY(dispatch() && x11->dragEvents.contains("Copy"));
    QVERIFY(releaseX11(inWayland));
    QTRY_VERIFY(dispatch() && events.contains("drop"));
}

void MultiDisplayTest::kmsKeysReachLauncherSearch()
{
    bqs::Compositor compositor;
    compositor.setSocketName(QStringLiteral("bqs-kms-keys-%1").arg(QCoreApplication::applicationPid()).toUtf8());
    compositor.setOwnsInput(true);
    bqs::NestedWindow window(&compositor, QStringLiteral("Kms-keys"));
    const QWaylandOutputMode mode({1024, 768}, 60000);
    window.resize(mode.size());
    compositor.addOutput({{QStringLiteral("Kms-keys"), mode, {}, 96, true, true},
                          QStringLiteral("KMS key test"), {}, {mode}, true}, &window);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *shell = compositor.findChild<bqs::shell::Shell *>();
    QVERIFY(shell);

    // What LibinputSeat delivers: the X11 scan code (evdev + 8) and nothing else.
    const auto key = [&compositor](quint32 evdev, bool pressed) {
        QKeyEvent event(pressed ? QEvent::KeyPress : QEvent::KeyRelease, Qt::Key_unknown, Qt::NoModifier,
                        evdev + 8, evdev, 0);
        if (pressed)
            compositor.handleKeyPress(&event);
        else
            compositor.handleKeyRelease(&event);
    };
    const auto tap = [&key](quint32 evdev) {
        key(evdev, true);
        key(evdev, false);
    };
    constexpr quint32 kKeyD = 32, kKeyE = 18, kKeyLeftShift = 42, kKeyDown = 108, kKeyEnter = 28;

    compositor.handleMousePress({400, 400}, Qt::RightButton);
    compositor.handleMouseRelease({400, 400}, Qt::RightButton, Qt::NoButton);
    bqs::shell::MenuView *menu = nullptr;
    for (const auto &layer : shell->layers()) {
        if (auto *candidate = qobject_cast<bqs::shell::MenuView *>(layer.widget))
            menu = candidate;
    }
    QVERIFY(menu);
    // The desktop menu's first item opens the launcher.
    tap(kKeyDown);
    tap(kKeyEnter);
    auto *search = menu->findChild<QLineEdit *>(QStringLiteral("searchEdit"));
    QVERIFY(search);
    QVERIFY(search->text().isEmpty());
    tap(kKeyD);
    key(kKeyLeftShift, true);
    tap(kKeyE);
    key(kKeyLeftShift, false);
    tap(kKeyE);
    QCOMPARE(search->text(), QStringLiteral("dEe"));
    // Escape closes the launcher, and it opens with an empty search again.
    constexpr quint32 kKeyEsc = 1;
    tap(kKeyEsc);
    QVERIFY(search->text().isEmpty());
}

void MultiDisplayTest::altTabWindowFocus_data()
{
    QTest::addColumn<bool>("ownsInput");
    QTest::newRow("nested") << false;
    QTest::newRow("kms") << true;
}

void MultiDisplayTest::altTabWindowFocus()
{
    QFETCH(bool, ownsInput);
    bqs::Compositor compositor;
    bqs::NestedWindow inputWindow(&compositor, QStringLiteral("BQS-1"));
    compositor.setSocketName(QStringLiteral("bqs-alt-tab-%1").arg(QCoreApplication::applicationPid()).toUtf8());
    compositor.setOutputSize({640, 480}, 60000);
    compositor.setOwnsInput(ownsInput);
    compositor.initialize();
    auto *wm = compositor.findChild<bqs::wm::WindowManager *>();
    QVERIFY(wm);

    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("wayland"));
    environment.insert(QStringLiteral("WAYLAND_DISPLAY"), QString::fromUtf8(compositor.socketName()));
    environment.insert(QStringLiteral("QT_WAYLAND_CLIENT_BUFFER_INTEGRATION"), QStringLiteral("shm"));
    environment.insert(QStringLiteral("QT_WAYLAND_DISABLE_WINDOWDECORATION"), QStringLiteral("1"));
    bqs::shell::ShellWidget::restoreClientEnvironment(environment);
    QProcess clients[3];
    const auto stopClients = qScopeGuard([&] {
        for (auto &client : clients) {
            if (client.state() != QProcess::NotRunning) {
                client.kill();
                client.waitForFinished();
            }
        }
    });
    for (qsizetype i = 0; i < 3; ++i) {
        clients[i].setProcessEnvironment(environment);
        clients[i].start(QCoreApplication::applicationFilePath(), {QStringLiteral("--probe-client")});
        QTRY_COMPARE(wm->windows().size(), i + 1);
    }
    const auto windows = wm->windowsInCreationOrder();
    auto *first = windows.at(0);
    auto *second = windows.at(1);
    auto *third = windows.at(2);

    // Observe both ordinary key events and the held keys sent to a new client.
    struct TabEvents { int key = 0; int enter = 0; } tabEvents;
    constexpr quint32 kKeyTab = 15, kKeyAlt = 56, kKeyShift = 42;
    auto *logger = wl_display_add_protocol_logger(compositor.display(),
            [](void *data, wl_protocol_logger_type type, const wl_protocol_logger_message *message) {
                if (type != WL_PROTOCOL_LOGGER_EVENT
                    || QByteArrayView(wl_resource_get_class(message->resource)) != "wl_keyboard") {
                    return;
                }
                auto &events = *static_cast<TabEvents *>(data);
                const QByteArrayView name(message->message->name);
                if (name == "enter") {
                    const wl_array *array = message->arguments[2].a;
                    const auto *keys = static_cast<const quint32 *>(array->data);
                    for (size_t i = 0; i < array->size / sizeof(*keys); ++i) {
                        if (keys[i] == kKeyTab)
                            ++events.enter;
                    }
                } else if (name == "key" && message->arguments[2].u == kKeyTab) {
                    ++events.key;
                }
            }, &tabEvents);
    QVERIFY(logger);
    const auto stopLogging = qScopeGuard([&] { wl_protocol_logger_destroy(logger); });

    const auto key = [&](quint32 evdev, bool pressed, bool repeat = false) {
        const QEvent::Type type = pressed ? QEvent::KeyPress : QEvent::KeyRelease;
        if (ownsInput) {
            QKeyEvent event(type, Qt::Key_unknown, Qt::NoModifier, evdev + 8, evdev, 0, {}, repeat);
            if (pressed)
                compositor.handleKeyPress(&event);
            else
                compositor.handleKeyRelease(&event);
        } else {
            QWindowSystemInterface::handleExtendedKeyEvent(&inputWindow, type, Qt::Key_unknown,
                                                          Qt::NoModifier, evdev + 8, evdev, 0, {}, repeat);
            QWindowSystemInterface::flushWindowSystemEvents();
        }
    };
    const auto tapTab = [&] { key(kKeyTab, true); key(kKeyTab, false); };
    const auto altTab = [&] { key(kKeyAlt, true); tapTab(); key(kKeyAlt, false); };

    wm->activate(first);
    tapTab();
    QCOMPARE(tabEvents.key, 2);
    QCOMPARE(wm->activeWindow(), first);

    key(kKeyAlt, true);
    key(kKeyTab, true);
    QCOMPARE(wm->activeWindow(), third);
    QCOMPARE(compositor.defaultSeat()->keyboardFocus(), third->view()->surface());
    key(kKeyTab, true, true);
    QCOMPARE(wm->activeWindow(), third);
    key(kKeyTab, false);
    tapTab();
    QCOMPARE(wm->activeWindow(), second);
    key(kKeyShift, true);
    key(kKeyTab, true);
    QCOMPARE(wm->activeWindow(), third);
    key(kKeyAlt, false);
    key(kKeyShift, false);
    key(kKeyTab, false);
    QCOMPARE(tabEvents.enter, 0);
    QCOMPARE(tabEvents.key, 2);

    altTab();
    QCOMPARE(wm->activeWindow(), second);
    altTab();
    QCOMPARE(wm->activeWindow(), third);
    wm->setMinimized(second, true);
    altTab();
    QCOMPARE(wm->activeWindow(), first);
    QVERIFY(second->isMinimized());
    tapTab();
    QCOMPARE(tabEvents.key, 4);
    QCOMPARE(tabEvents.enter, 0);
}

void MultiDisplayTest::wallpaperOnBothDisplays()
{
    QTemporaryDir temporary;
    const QByteArray oldSettings = qgetenv("BQS_DESKTOP_SETTINGS_FILE");
    const QByteArray oldDirectory = qgetenv("BQS_DESKTOP_DIRECTORY");
    qputenv("BQS_DESKTOP_SETTINGS_FILE", temporary.filePath("desktop.ini").toUtf8());
    qputenv("BQS_DESKTOP_DIRECTORY", temporary.filePath("Desktop").toUtf8());
    const auto restore = qScopeGuard([oldSettings, oldDirectory] {
        if (oldSettings.isNull())
            qunsetenv("BQS_DESKTOP_SETTINGS_FILE");
        else
            qputenv("BQS_DESKTOP_SETTINGS_FILE", oldSettings);
        if (oldDirectory.isNull())
            qunsetenv("BQS_DESKTOP_DIRECTORY");
        else
            qputenv("BQS_DESKTOP_DIRECTORY", oldDirectory);
    });
    bqs::Compositor compositor;
    compositor.setSocketName(QStringLiteral("bqs-wallpaper-%1").arg(QCoreApplication::applicationPid()).toUtf8());
    bqs::NestedWindow left(&compositor, QStringLiteral("Wallpaper-1"));
    bqs::NestedWindow right(&compositor, QStringLiteral("Wallpaper-2"));
    const QWaylandOutputMode mode({640, 480}, 60000);
    for (int i = 0; i < 2; ++i) {
        auto *window = i == 0 ? &left : &right;
        window->resize(mode.size());
        compositor.addOutput({{QStringLiteral("Wallpaper-%1").arg(i + 1), mode, {i * 640, 0}, 96, true, i == 0},
                              QStringLiteral("Wallpaper test"), {}, {mode}, true}, window);
    }
    QImage leftFrame, rightFrame;
    connect(&left, &bqs::NestedWindow::frameRendered, this, [&] { leftFrame = readCurrentFrame(); });
    connect(&right, &bqs::NestedWindow::frameRendered, this, [&] { rightFrame = readCurrentFrame(); });
    left.show();
    right.show();
    QVERIFY(QTest::qWaitForWindowExposed(&left));
    QVERIFY(QTest::qWaitForWindowExposed(&right));
    QImage wallpaper(4, 2, QImage::Format_RGBA8888);
    wallpaper.fill(QColor("#c03020"));
    QVERIFY(wallpaper.save(temporary.filePath("wallpaper.png")));
    auto *shell = compositor.findChild<bqs::shell::Shell *>();
    QVERIFY(shell);
    shell->handleDesktopPress({400, 400}, Qt::RightButton);
    shell->handlePointerRelease({400, 400}, Qt::RightButton);
    QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QVERIFY(shell->handleKeyPress(&down));
    QVERIFY(shell->handleKeyPress(&enter));
    bqs::shell::MenuView *menu = nullptr;
    for (const auto &layer : shell->layers()) {
        if (auto *candidate = qobject_cast<bqs::shell::MenuView *>(layer.widget))
            menu = candidate;
    }
    QVERIFY(menu);
    auto *search = menu->findChild<QLineEdit *>(QStringLiteral("searchEdit"));
    auto *applications = menu->findChild<QListView *>(QStringLiteral("appView"));
    // Searching for what it sets finds the Desktop preferences.
    search->setText(QStringLiteral("wallpaper"));
    const auto desktopAction = [applications] {
        for (int row = 0; row < applications->model()->rowCount(); ++row) {
            const auto index = applications->model()->index(row, 0);
            if (index.data().toString() == QLatin1String("Desktop"))
                return index;
        }
        return QModelIndex();
    };
    QTRY_VERIFY(desktopAction().isValid());
    QSignalSpy requested(shell, &bqs::shell::Shell::preferencesRequested);
    QTest::mouseClick(applications->viewport(), Qt::LeftButton, Qt::NoModifier,
                     applications->visualRect(desktopAction()).center());
    QCOMPARE(requested.size(), 1);
    QCOMPARE(requested.first().first().toString(), QStringLiteral("bqs-desktop-settings"));

    // What Desktop sends on Apply, over the session bus when there is one.
    bqs::preferences::BusDesktopBackend backend;
    auto settings = backend.isConnected() ? backend.settings()
                                          : shell->findChild<bqs::shell::Desktop *>()->options();
    settings.image = temporary.filePath("wallpaper.png");
    settings.placement = bqs::settings::Placement::Stretched;
    QString error;
    if (backend.isConnected())
        error = backend.apply(settings);
    else
        shell->findChild<bqs::shell::Desktop *>()->apply(settings, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    // Both outputs must repaint even when the secondary had no backdrop yet.
    QTRY_COMPARE(leftFrame.pixelColor(200, 300), QColor("#c03020"));
    // The unused column below the Deskbar belongs to the desktop too.
    QTRY_COMPARE(leftFrame.pixelColor(600, 300), QColor("#c03020"));
    QTRY_COMPARE(rightFrame.pixelColor(200, 300), QColor("#c03020"));
    const QString artifacts = qEnvironmentVariable("BQS_TEST_ARTIFACTS");
    if (!artifacts.isEmpty()) {
        leftFrame.save(artifacts + QStringLiteral("/wallpaper-primary.png"));
        rightFrame.save(artifacts + QStringLiteral("/wallpaper-secondary.png"));
    }
}

void MultiDisplayTest::extendedDesktop()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString artifactDirectory = qEnvironmentVariable("BQS_TEST_ARTIFACTS");
    if (!artifactDirectory.isEmpty())
        QDir().mkpath(artifactDirectory);
    qputenv("BQS_SETTINGS_FILE", temporary.filePath(QStringLiteral("settings.ini")).toUtf8());
    bqs::Compositor compositor;
    compositor.setSocketName(QStringLiteral("bqs-displays-test-%1").arg(QCoreApplication::applicationPid()).toUtf8());
    bqs::NestedWindow left(&compositor, QStringLiteral("Nested-1"));
    bqs::NestedWindow right(&compositor, QStringLiteral("Nested-2"));
    const QWaylandOutputMode mode({640, 480}, 60000);
    for (int index = 0; index < 2; ++index) {
        auto *window = index == 0 ? &left : &right;
        window->resize(mode.size());
        window->setTitle(QStringLiteral("BQS display integration test %1").arg(index + 1));
        compositor.addOutput({{QStringLiteral("Nested-%1").arg(index + 1), mode, {index * 640, 0}, 96, true, index == 0},
                              QStringLiteral("Integration test display"), {}, {mode, {{800, 600}, 60000}}, true}, window);
    }
    auto *manager = compositor.displayManager();
    manager->setApplyHandler([&](const auto &configurations, QString *) {
        for (const auto &c : configurations)
            (c.id == QStringLiteral("Nested-1") ? left : right).applyConfiguration(c);
        return true;
    });
    // Capture the current draw buffer before swap makes its contents undefined.
    // QOpenGLWindow::grabFramebuffer() can bind a different read framebuffer.
    QImage leftFrame, rightFrame;
    quint64 leftFrames = 0;
    connect(&left, &bqs::NestedWindow::frameRendered, this, [&] { leftFrame = readCurrentFrame(); ++leftFrames; });
    connect(&right, &bqs::NestedWindow::frameRendered, this, [&] { rightFrame = readCurrentFrame(); });
    left.show();
    right.show();
    QVERIFY(QTest::qWaitForWindowExposed(&left));
    QVERIFY(QTest::qWaitForWindowExposed(&right));
    auto *wm = compositor.findChild<bqs::wm::WindowManager *>();
    auto *shell = compositor.findChild<bqs::shell::Shell *>();
    QVERIFY(wm && shell);
    QProcess client;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("wayland"));
    environment.insert(QStringLiteral("WAYLAND_DISPLAY"), QString::fromUtf8(compositor.socketName()));
    environment.insert(QStringLiteral("QT_WAYLAND_CLIENT_BUFFER_INTEGRATION"), QStringLiteral("shm"));
    environment.insert(QStringLiteral("QT_WAYLAND_DISABLE_WINDOWDECORATION"), QStringLiteral("1"));
    environment.remove(QStringLiteral("QT_SCALE_FACTOR"));
    environment.insert(QStringLiteral("QT_ENABLE_HIGHDPI_SCALING"), QStringLiteral("1"));
    bqs::shell::ShellWidget::restoreClientEnvironment(environment);
    client.setProcessEnvironment(environment);
    QByteArray output;
    QJsonObject report;
    const auto stopClient = qScopeGuard([&] {
        if (client.state() != QProcess::NotRunning) {
            client.kill();
            client.waitForFinished();
        }
        client.disconnect(this);
    });
    connect(&client, &QProcess::readyReadStandardOutput, this, [&] {
        output += client.readAllStandardOutput();
        while (output.contains('\n')) {
            const int end = output.indexOf('\n');
            const auto line = output.left(end);
            output.remove(0, end + 1);
            const auto document = QJsonDocument::fromJson(line);
            if (document.isObject())
                report = document.object();
        }
    });
    client.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--probe-client")});
    QVERIFY(client.waitForStarted());
    QTRY_VERIFY_WITH_TIMEOUT(!wm->windows().isEmpty(), 10000);
    auto *window = wm->windows().first();
    QCOMPARE(window->title(), QStringLiteral("BQS multi-display probe"));
    QTRY_COMPARE(report[QStringLiteral("screens")].toArray().size(), 2);
    qInfo().noquote() << "Initial Wayland outputs:" << QJsonDocument(report).toJson(QJsonDocument::Compact);

    // The settings action must be reachable through the actual launcher.
    shell->handleDesktopPress({400, 400}, Qt::RightButton);
    shell->handlePointerRelease({400, 400}, Qt::RightButton);
    bqs::shell::MenuView *menu = nullptr;
    for (const auto &layer : shell->layers()) {
        if (auto *candidate = qobject_cast<bqs::shell::MenuView *>(layer.widget))
            menu = candidate;
    }
    QVERIFY(menu);
    // The desktop context menu opens the application launcher on request.
    QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QVERIFY(shell->handleKeyPress(&down));
    QVERIFY(shell->handleKeyPress(&enter));
    auto *search = menu->findChild<QLineEdit *>(QStringLiteral("searchEdit"));
    auto *applications = menu->findChild<QListView *>(QStringLiteral("appView"));
    QVERIFY(search && applications);
    search->setText(QStringLiteral("resolution"));
    QTRY_COMPARE(applications->model()->rowCount(), 1);
    QCOMPARE(applications->model()->index(0, 0).data().toString(), QStringLiteral("Displays"));
    QSignalSpy requested(shell, &bqs::shell::Shell::preferencesRequested);
    QTest::mouseClick(applications->viewport(), Qt::LeftButton, Qt::NoModifier,
                     applications->visualRect(applications->model()->index(0, 0)).center());
    QCOMPARE(requested.size(), 1);
    QCOMPARE(requested.first().first().toString(), QStringLiteral("bqs-display-settings"));

    // One actual wl_shm buffer must stay current in two independent GL contexts.
    window->setPosition({450, 150});
    window->markPlaced();
    const auto colorAt = [&](bqs::NestedWindow &target, QPoint point) {
        const auto &image = &target == &left ? leftFrame : rightFrame;
        return image.rect().contains(point) ? image.pixelColor(point) : QColor();
    };
    QTRY_COMPARE(colorAt(left, {600, 220}), QColor(QStringLiteral("#22bb44")));
    QTRY_COMPARE(colorAt(right, {60, 220}), QColor(QStringLiteral("#22bb44")));
    client.write("color #3355dd\n");
    QTRY_COMPARE(colorAt(left, {600, 220}), QColor(QStringLiteral("#3355dd")));
    QTRY_COMPARE(colorAt(right, {60, 220}), QColor(QStringLiteral("#3355dd")));
    if (!artifactDirectory.isEmpty()) {
        QVERIFY(leftFrame.save(artifactDirectory + QStringLiteral("/spanning-left.png")));
        QVERIFY(rightFrame.save(artifactDirectory + QStringLiteral("/spanning-right.png")));
    }

    compositor.handleMouseMove({700, 220});
    compositor.handleMousePress({700, 220}, Qt::LeftButton);
    compositor.handleMouseRelease({700, 220}, Qt::LeftButton, Qt::NoButton);
    QTRY_COMPARE(report[QStringLiteral("clicks")].toInt(), 1);
    const QPoint tab = window->tabRect().topLeft() + QPoint(45, window->tabRect().height() / 2);
    compositor.handleMouseMove(tab);
    compositor.handleMousePress(tab, Qt::LeftButton);
    compositor.handleMouseMove(tab + QPoint(250, 0));
    compositor.handleMouseRelease(tab + QPoint(250, 0), Qt::LeftButton, Qt::NoButton);
    QTRY_VERIFY(window->position().x() >= 640);
    client.write("report\n");
    QTRY_COMPARE(window->view()->output()->position(), QPoint(640, 0));

    client.write("fullscreen Nested-2\n");
    QTRY_VERIFY(window->isFullscreen());
    QTRY_COMPARE(window->clientRect(), QRect(640, 0, 640, 480));
    QTRY_COMPARE(window->view()->surface()->destinationSize(), QSize(640, 480));
    client.write("color #cc5522\n");
    QTRY_COMPARE(colorAt(right, {300, 220}), QColor(QStringLiteral("#cc5522")));
    client.write("color #3355dd\n");
    QTRY_COMPARE(colorAt(right, {300, 220}), QColor(QStringLiteral("#3355dd")));
    QVERIFY(colorAt(left, {300, 300}) != QColor(QStringLiteral("#3355dd")));

    // A moved, scaled monitor keeps its fullscreen window and becomes primary.
    const auto original = manager->configurations();
    auto mixed = original;
    mixed[0].primary = false;
    mixed[1].primary = true;
    mixed[1].dpi = 144;
    mixed[1].position = {-427, -100};
    QString error;
    QVERIFY2(manager->preview(mixed, &error), qPrintable(error));
    QTRY_COMPARE(window->clientRect(), QRect(-427, -100, 427, 320));
    client.write("report\n");
    const auto reportedScreen = [&](const QString &name) {
        for (const auto &screen : report[QStringLiteral("screens")].toArray()) {
            if (screen.toObject()[QStringLiteral("name")].toString() == name)
                return screen.toObject();
        }
        return QJsonObject();
    };
    QTRY_COMPARE(reportedScreen(QStringLiteral("Nested-2"))[QStringLiteral("width")].toInt(), 427);
    QTRY_COMPARE(report[QStringLiteral("windowRatio")].toDouble(), 1.5);
    qInfo().noquote() << "Mixed DPI Wayland outputs:" << QJsonDocument(report).toJson(QJsonDocument::Compact);
    QTRY_COMPARE(colorAt(right, {300, 220}), QColor(QStringLiteral("#3355dd")));
    // What Displays does when its window closes with the preview unconfirmed.
    QVERIFY2(manager->revert(&error), qPrintable(error));
    QVERIFY(!manager->previewPending());
    QTRY_COMPARE(window->clientRect(), QRect(640, 0, 640, 480));

    auto single = original;
    single[1].enabled = false;
    QVERIFY2(manager->preview(single, &error), qPrintable(error));
    QTRY_VERIFY(!right.isVisible());
    QTRY_COMPARE(window->clientRect(), QRect(0, 0, 640, 480));
    client.write("report\n");
    QTRY_COMPARE(report[QStringLiteral("screens")].toArray().size(), 1);
    QVERIFY2(manager->revert(&error), qPrintable(error));
    QTRY_VERIFY(right.isVisible());
    client.write("report\n");
    QTRY_COMPARE(report[QStringLiteral("screens")].toArray().size(), 2);

    auto resized = original;
    resized[0].mode = QWaylandOutputMode({800, 600}, 60000);
    resized[1].position = {800, 0};
    QVERIFY2(manager->preview(resized, &error), qPrintable(error));
    QTRY_COMPARE(leftFrame.size(), QSize(800, 600));
    QTRY_COMPARE(reportedScreen(QStringLiteral("Nested-1"))[QStringLiteral("width")].toInt(), 800);
    QVERIFY2(manager->revert(&error), qPrintable(error));
    QTRY_COMPARE(leftFrame.size(), QSize(640, 480));
    QTRY_COMPARE(reportedScreen(QStringLiteral("Nested-1"))[QStringLiteral("width")].toInt(), 640);

    // External host resizes also update wl_output and keep the next output beside it.
    left.resize({720, 480});
    QTRY_COMPARE(manager->configurations()[0].mode.size(), QSize(720, 480));
    QTRY_COMPARE(manager->configurations()[1].position, QPoint(720, 0));
    QVERIFY2(manager->preview(original, &error), qPrintable(error));
    QVERIFY2(manager->confirm(&error), qPrintable(error));
    QTRY_COMPARE(leftFrame.size(), QSize(640, 480));

    // Save reviewable screenshots when explicitly requested by the local run.
    if (!artifactDirectory.isEmpty()) {
        left.resize({1000, 760});
        QTRY_COMPARE(leftFrame.size(), QSize(1000, 760));
        QVERIFY(rightFrame.save(artifactDirectory + QStringLiteral("/secondary.png")));
    }
    right.close();
    QTRY_COMPARE(manager->displays().size(), 1);
    client.write("report\n");
    QTRY_COMPARE(report[QStringLiteral("screens")].toArray().size(), 1);
    client.terminate();
    QTRY_COMPARE(client.state(), QProcess::NotRunning);
    qInfo().noquote() << "Wayland client diagnostics:" << client.readAllStandardError();
}

int main(int argc, char **argv)
{
    const bool probe = argc > 1 && QByteArray(argv[1]) == "--probe-client";
    if (!probe) {
        // Parent framebuffer samples are in native pixels; the Wayland client
        // retains normal per-screen DPI handling.
        qputenv("QT_ENABLE_HIGHDPI_SCALING", "0");
        qputenv("BQS_NO_XWAYLAND", "1");
        bqs::shell::ShellWidget::disableBackingStoreBlits();
        QSurfaceFormat format;
        format.setRenderableType(QSurfaceFormat::OpenGL);
        format.setVersion(1, 3);
        format.setProfile(QSurfaceFormat::CompatibilityProfile);
        QSurfaceFormat::setDefaultFormat(format);
    }
    QApplication app(argc, argv);
#ifdef BQS_HAVE_STYLE
    if (!probe) {
        app.setStyle(new bqs::style::BQSStyle);
        app.setPalette(app.style()->standardPalette());
    }
#endif
    app.setQuitOnLastWindowClosed(false);
    QCoreApplication::setOrganizationName(QStringLiteral("BQS-Tests"));
    QCoreApplication::setApplicationName(QStringLiteral("MultiDisplayTest"));
    if (probe)
        return runProbe(app);
    MultiDisplayTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_multidisplay.moc"
