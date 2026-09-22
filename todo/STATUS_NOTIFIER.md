# B.QS Status Area / StatusNotifierItem Design

This document defines the initial design for application status icons ("system tray") in B.QS.

The modern status area is based on the StatusNotifierItem ecosystem rather than XEmbed. B.QS acts as the StatusNotifierWatcher and StatusNotifierHost for the desktop session, imports application-provided StatusNotifierItems over D-Bus, and renders them as compositor-owned shell widgets inside the Deskbar.

The implementation should be compatible with the de-facto KDE naming used by Qt and much existing software:

```text
org.kde.StatusNotifierWatcher
org.kde.StatusNotifierItem
```

while remaining architecturally neutral and allowing compatibility with the freedesktop naming where useful:

```text
org.freedesktop.StatusNotifierWatcher
org.freedesktop.StatusNotifierItem
```

Internally B.QS should use generic class names such as `StatusNotifierWatcher`, `StatusNotifierHost`, `StatusNotifierManager`, and `StatusNotifierItemProxy` rather than exposing KDE naming throughout the codebase.

---

# Goals

The B.QS status area should:

- display modern application status icons in the Deskbar;
- support Qt `QSystemTrayIcon`, KDE StatusNotifierItem, AppIndicator/Ayatana-style clients, and similar implementations;
- keep all visual presentation compositor-owned;
- avoid creating extra shell platform windows;
- render status icons through the normal `ShellWidget` / Qt Widgets / `QPainter` path;
- support application-provided menus through `com.canonical.dbusmenu`;
- preserve correct Wayland activation semantics;
- remain independent of the OpenGL renderer;
- keep XEmbed legacy compatibility isolated and optional.

StatusNotifierItem is a shell/session integration protocol. It does not belong in the compositor renderer or Wayland surface protocol implementation.

---

# High-level architecture

```text
application
QSystemTrayIcon / KStatusNotifierItem / AppIndicator
        │
        │ session D-Bus
        ▼
StatusNotifierWatcher
        │
        ▼
StatusNotifierHost
        │
        ▼
StatusNotifierManager
        │
        ├── StatusNotifierItemProxy
        ├── StatusNotifierItemProxy
        └── StatusNotifierItemProxy
                    │
                    ▼
                 Deskbar
          ┌────┬────┬────┐
          │ 🔊 │ 📡 │ ...│
          └────┴────┴────┘
```

The Deskbar knows only about B.QS-side status-item models and widgets. D-Bus protocol details stay below the UI layer.

---

# The three protocol roles

The StatusNotifier ecosystem has three distinct roles:

```text
StatusNotifierItem
    application-owned status object

StatusNotifierWatcher
    registry of available items and hosts

StatusNotifierHost
    desktop component that actually displays items
```

B.QS needs both the Watcher and Host roles.

The Watcher should start early in the B.QS desktop session so applications can detect immediately that a status area exists.

---

# StatusNotifierWatcher

The primary compatibility service should be:

```text
service:
    org.kde.StatusNotifierWatcher

object path:
    /StatusNotifierWatcher

interface:
    org.kde.StatusNotifierWatcher
```

The relevant API is conceptually:

```cpp
RegisterStatusNotifierItem(QString serviceOrPath);
RegisterStatusNotifierHost(QString service);

QStringList RegisteredStatusNotifierItems;
bool IsStatusNotifierHostRegistered;
int ProtocolVersion;
```

with registration signals such as:

```cpp
StatusNotifierItemRegistered(QString id);
StatusNotifierItemUnregistered(QString id);
```

B.QS should internally normalize registrations into:

```cpp
struct StatusNotifierAddress {
    QString service;
    QDBusObjectPath path;
};
```

`RegisterStatusNotifierItem()` can receive either a D-Bus service name or an object path.

Conceptually:

```text
RegisterStatusNotifierItem("org.example.Application")

→ service = "org.example.Application"
→ path    = "/StatusNotifierItem"
```

or:

```text
RegisterStatusNotifierItem("/StatusNotifierItem")

→ service = sender service
→ path    = "/StatusNotifierItem"
```

The stable internal identity must be based on service plus object path rather than process name or PID, because one process may expose multiple StatusNotifierItems.

For example:

```text
:1.72/StatusNotifierItem
org.telegram.desktop/StatusNotifierItem
```

---

# StatusNotifierHost

The Deskbar/status area should register a StatusNotifierHost with the Watcher.

The Host is conceptually separate from the Watcher even if both live inside the same B.QS process.

A possible organization is:

```text
StatusNotifierWatcher
    registry and protocol endpoint

StatusNotifierHost
    host registration / presence

StatusNotifierManager
    B.QS-side item lifecycle and model ownership
```

The rest of the shell should not need to know whether Watcher and Host share the same process.

---

# StatusNotifierItemProxy

Each registered application item should be represented by a proxy object such as:

```cpp
class StatusNotifierItemProxy final : public QObject
{
    Q_OBJECT

public:
    QString id() const;
    QString title() const;
    QString status() const;
    QString category() const;

    QIcon icon() const;
    QIcon attentionIcon() const;
    QIcon overlayIcon() const;

    QString toolTipTitle() const;
    QString toolTipSubTitle() const;

    bool itemIsMenu() const;
    QDBusObjectPath menuPath() const;

    void activate(QPoint globalPos);
    void secondaryActivate(QPoint globalPos);
    void contextMenu(QPoint globalPos);
    void scroll(int delta, Qt::Orientation orientation);

    void provideActivationToken(const QString &token);
};
```

The exact API may evolve, but protocol details should terminate at this layer.

When a new item appears, B.QS should fetch its current properties and then subscribe to dynamic updates.

Important properties include:

```text
Id
Title
Category
Status

IconName
IconPixmap
IconThemePath

OverlayIconName
OverlayIconPixmap

AttentionIconName
AttentionIconPixmap

ToolTip

ItemIsMenu
Menu
```

Expected `Status` values include:

```text
Passive
Active
NeedsAttention
```

Expected categories include:

```text
ApplicationStatus
Communications
SystemServices
Hardware
```

B.QS should preserve these values even if the initial Deskbar policy is deliberately simple.

---

# Dynamic updates

A StatusNotifierItem is not static.

The proxy must react to status-item signals and D-Bus property changes, including updates equivalent to:

```text
NewTitle
NewIcon
NewAttentionIcon
NewOverlayIcon
NewToolTip
NewStatus
NewIconThemePath
NewMenu
PropertiesChanged
```

The implementation should tolerate clients that use different but compatible update mechanisms.

Unknown properties must be ignored safely rather than treated as protocol errors.

---

# Item lifecycle

Lifecycle handling must be robust.

B.QS should track D-Bus ownership for every registered item using facilities such as:

```text
QDBusServiceWatcher
NameOwnerChanged
```

When the owning D-Bus service disappears:

```text
service vanishes
    ↓
StatusNotifierManager removes item
    ↓
Deskbar removes StatusNotifierWidget
    ↓
Watcher emits unregister notification
```

The implementation must correctly handle:

- application exit;
- application crash;
- D-Bus service replacement;
- duplicate registration;
- re-registration;
- stale registrations;
- multiple items from one process.

An invalid or unreachable item should not leave a permanent dead icon in the Deskbar.

---

# Private B.QS session D-Bus

B.QS should own the D-Bus environment used by applications in the B.QS desktop session.

This matters especially for nested development.

If B.QS inherits the host desktop's existing session bus:

```text
GNOME / Plasma host session
        │
        └── existing org.kde.StatusNotifierWatcher
```

then B.QS may be unable to own its own Watcher service.

The desired architecture is therefore:

```text
host desktop session bus
        │
        │ development environment only
        │
        ▼
       B.QS
        │
        └── B.QS session bus
                  │
                  ├── StatusNotifierWatcher
                  ├── StatusNotifierHost
                  ├── Qt applications
                  ├── GTK applications
                  ├── SDL applications
                  └── other B.QS session clients
```

Applications launched by B.QS should receive the B.QS session's `DBUS_SESSION_BUS_ADDRESS`.

The exact process used to launch or supervise the bus can be decided separately, but session ownership should be explicit.

---

# Icon selection

StatusNotifierItems can expose icons either by theme name or by raw pixmap data.

The preferred lookup order is:

```text
IconName
    ↓
resolve through icon theme

fallback:
IconPixmap
```

Theme names are preferable because they avoid transferring image data unnecessarily and allow the desktop to choose an appropriate icon size.

B.QS must nevertheless support `IconPixmap` fully because many real applications rely on it.

---

# Multiple pixmap sizes

An item may provide several image sizes, for example:

```text
16x16
22x22
32x32
48x48
```

B.QS should choose the source closest to the actual Deskbar status-icon size and scale only when necessary.

The same policy applies to:

```text
IconPixmap
AttentionIconPixmap
OverlayIconPixmap
ToolTip icon pixmaps
```

---

# Big-endian correctness

The target SPARC platform is big-endian.

StatusNotifier pixmap data therefore requires explicit attention to byte ordering.

B.QS must not assume x86/little-endian memory layout when constructing `QImage` objects from D-Bus pixmap data.

This deserves dedicated tests on both:

```text
little-endian development machine
big-endian SPARC target
```

so status icons cannot silently swap color channels or produce invalid alpha on the target system.

---

# Status policy

For the first version, keep the Deskbar policy simple:

```text
Active
    visible

NeedsAttention
    visible
    visually emphasized

Passive
    visible initially
```

The protocol allows hosts to hide passive items, but B.QS does not need hidden-item management in the first implementation.

A future version may add:

```text
hidden / collapsed passive items
per-item visibility preferences
attention animation or emphasis
```

but these are shell policy rather than protocol requirements.

---

# Tooltips

The item tooltip may include:

```text
icon
title
subtitle
```

The subtitle may contain a limited markup subset.

B.QS may either:

```text
support the permitted subset
```

or:

```text
strip markup and display plain text
```

The initial implementation should prefer robustness over HTML-like complexity.

Tooltip rendering itself should remain a B.QS shell widget, not an application-created platform window.

---

# Input handling

The natural mapping is:

```text
left click
    → Activate(x, y)

middle click
    → SecondaryActivate(x, y)

right click
    → DBusMenu or ContextMenu(x, y)

mouse wheel
    → Scroll(delta, "vertical" / "horizontal")
```

The coordinates passed to the application are screen/global coordinates and are hints.

B.QS can derive them from:

```text
output geometry
+ Deskbar geometry
+ status widget geometry
+ pointer position
```

because the compositor owns the full desktop coordinate space.

---

# ItemIsMenu

Some items advertise:

```text
ItemIsMenu = true
```

For these, primary activation should normally open the menu rather than invoke the application's normal `Activate()` behavior.

Conceptually:

```cpp
void StatusNotifierWidget::primaryClick()
{
    if (item->itemIsMenu())
        openMenu();
    else
        item->activate(globalPosition());
}
```

---

# DBusMenu

StatusNotifierItem can expose a menu through the `Menu` property.

The property contains an object path to an object implementing:

```text
com.canonical.dbusmenu
```

This is only a D-Bus interface name. B.QS does not need to depend on Canonical libraries or Ubuntu components.

The application exports a logical menu tree rather than a native popup window.

Conceptually:

```text
StatusNotifierItem
    │
    └── Menu = /MenuBar
             │
             ▼
      com.canonical.dbusmenu
             │
             ├── GetLayout()
             ├── AboutToShow()
             ├── Event()
             ├── LayoutUpdated
             └── ItemsPropertiesUpdated
```

Typical menu-item properties include:

```text
label
enabled
visible
icon-name
icon-data
shortcut
toggle-type
toggle-state
children-display
```

The application may expose a tree such as:

```text
root
├── Open
├── Preferences
├── ──────────
├── Status
│   ├── Available ✓
│   ├── Busy
│   └── Away
└── Quit
```

B.QS renders that logical structure using its own shell menu implementation.

---

# DBusMenu rendering path

The desired path is:

```text
application
    │
    │ com.canonical.dbusmenu
    ▼
DBusMenuModel
    │
    ▼
ShellMenuModel / menu adapter
    │
    ▼
ShellMenuWidget
    │
    ▼
BQSStyle
```

This gives tray menus the same visual language as the rest of the B.QS shell.

When the user selects an item, B.QS sends the corresponding event back to the application.

For example:

```text
user clicks "Quit"
        │
        ▼
Event(itemId, "clicked", ...)
        │
        ▼
application handles the action
```

B.QS does not implement the application's command locally.

---

# DBusMenu must be dynamic

The importer must not assume the menu tree is permanent.

The protocol supports dynamic updates through:

```text
GetLayout()
AboutToShow()
Event()
LayoutUpdated
ItemsPropertiesUpdated
```

Before opening a submenu or menu, B.QS may need to call `AboutToShow()` and refresh the layout.

The DBusMenu integration should therefore behave as an asynchronous remote model rather than a one-time import.

A suitable internal abstraction is:

```cpp
class DBusMenuModel : public QAbstractItemModel
{
    // remote menu tree
};
```

or another equivalent model structure.

The model should be reusable beyond StatusNotifierItem if B.QS later encounters other DBusMenu producers.

---

# Menu fallback

If an item provides a DBusMenu object, B.QS should prefer importing and rendering it itself.

If no usable DBusMenu is available, B.QS can fall back to:

```text
ContextMenu(x, y)
```

which asks the application to handle context-menu presentation itself.

The two paths should remain distinct.

---

# Shell-owned menus

B.QS must not implement tray menus using ordinary top-level `QMenu::popup()` windows if that would create host-session platform windows.

Instead:

```text
DBusMenuModel
      │
      ▼
ShellMenuWidget
      │
QWidget / BQSStyle / QPainter
      │
      ▼
ShellWidget rendering
      │
      ▼
B.QS compositor
```

This follows the same compositor-owned rendering model as Deskbar, desktop UI, and other shell elements.

---

# Wayland activation

Activation must remain compatible with Wayland's focus/activation model.

The KDE StatusNotifierItem ecosystem can expose:

```text
ProvideXdgActivationToken(QString token)
```

B.QS should leave room for this from the beginning.

A future full activation path can be:

```text
pointer click
      │
      ▼
B.QS creates xdg-activation token
      │
      ▼
ProvideXdgActivationToken(token)
      │
      ▼
Activate()
```

Because B.QS is itself the compositor, it is in the correct position to generate and validate activation tokens.

This is preferable to X11-style arbitrary window raising.

---

# WindowId

Some StatusNotifier implementations expose legacy X11-oriented window identifiers.

Native Wayland activation must not depend on them.

`WindowId` or equivalent X11 hints should be accepted where present and ignored safely unless B.QS is specifically dealing with an XWayland compatibility case.

---

# Deskbar integration

The status area should fit naturally next to the existing Deskbar application widget.

Conceptually:

```text
Deskbar : ShellWidget
 ├── RunningAppsWidget
 ├── StatusAreaWidget
 │    ├── StatusNotifierWidget
 │    ├── StatusNotifierWidget
 │    └── StatusNotifierWidget
 └── ClockWidget
```

A single icon widget can remain very small:

```cpp
class StatusNotifierWidget final : public QWidget
{
    Q_OBJECT

    StatusNotifierItemProxy *m_item = nullptr;
};
```

Its paint path is ordinary Qt:

```cpp
void StatusNotifierWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    m_item->icon().paint(&painter, rect(), Qt::AlignCenter);
}
```

The actual shell rendering path remains:

```text
StatusNotifierWidget
        │
        ▼
QPainter
        │
        ▼
ShellWidget backing image
        │
        ▼
B.QS compositor-owned texture
        │
        ▼
final composition
```

StatusNotifierItem therefore has no direct dependency on the OpenGL renderer.

---

# Recommended source layout

A clean split is:

```text
shell/
├── deskbar/
│   ├── Deskbar
│   ├── RunningAppsWidget
│   └── status/
│       ├── StatusAreaWidget
│       └── StatusNotifierWidget
│
├── menu/
│   ├── ShellMenuWidget
│   └── ShellMenuModel
│
└── statusnotifier/
    ├── StatusNotifierWatcher
    ├── StatusNotifierHost
    ├── StatusNotifierManager
    ├── StatusNotifierItemProxy
    ├── StatusNotifierTypes
    └── DBusMenuModel
```

The split is intentional:

```text
shell/statusnotifier/
    understands D-Bus and remote protocols

shell/deskbar/status/
    understands models, interaction, layout and QWidget rendering
```

The Deskbar should not contain raw D-Bus protocol code.

---

# Native B.QS status widgets vs application status items

The B.QS status area should not become a dumping ground for every desktop service.

The following concepts should remain separate:

```text
StatusNotifierItem / DBusMenu
    application status area compatibility

org.freedesktop.Notifications
    notifications / transient desktop messages

MPRIS
    media-player integration

NetworkManager
UPower
BlueZ
PipeWire / audio service
    possible native B.QS status widgets
```

For example, volume, network, battery, clock, or Bluetooth may eventually be better as native B.QS `ShellWidget`s rather than applications pretending to be StatusNotifierItems.

SNI is primarily the compatibility mechanism for application-provided status entries.

---

# AppIndicator / Ayatana compatibility

B.QS should aim to work with the common AppIndicator/Ayatana ecosystem without making it a hard architectural dependency.

The core importer should therefore:

- accept normal StatusNotifierItem registration;
- tolerate extra unknown properties;
- tolerate non-default object paths;
- avoid assumptions tied only to Qt/KDE clients;
- import DBusMenu generically.

Optional Ayatana-specific extensions can be added later only if real applications require them.

---

# XEmbed legacy tray

XEmbed should not be part of the first StatusNotifier implementation.

The preferred future architecture is:

```text
legacy X11 tray icon
        │
        │ XEmbed
        ▼
B.QS XEmbed → SNI bridge
        │
        ▼
StatusNotifierManager
        │
        ▼
Deskbar
```

The Deskbar therefore continues to understand only one status-item model.

This bridge belongs with XWayland compatibility and should remain separate from the native SNI implementation.

---

# Suggested implementation order

```text
1. private B.QS session D-Bus

2. org.kde.StatusNotifierWatcher

3. StatusNotifierHost registration

4. StatusNotifierManager lifecycle

5. StatusNotifierItemProxy
   ├── properties
   ├── dynamic updates
   └── service disappearance

6. IconName / IconPixmap
   ├── size selection
   └── big-endian correctness

7. StatusAreaWidget / StatusNotifierWidget

8. Activate / SecondaryActivate / Scroll

9. ToolTip

10. com.canonical.dbusmenu
    ├── GetLayout
    ├── AboutToShow
    ├── Event
    ├── LayoutUpdated
    └── ItemsPropertiesUpdated

11. ItemIsMenu

12. Wayland xdg-activation token integration

13. org.freedesktop.* compatibility aliases if useful

14. AppIndicator/Ayatana compatibility fixes as required by real software

15. XEmbed → SNI compatibility bridge with XWayland
```

---

# Non-goals for the first version

The first implementation does not need:

- hidden/passive-item overflow UI;
- per-item user configuration;
- animations;
- KDE Frameworks dependency;
- libdbusmenu dependency;
- XEmbed tray support;
- application-specific hacks unless a real compatibility issue requires one.

QtDBus plus B.QS shell widgets should be sufficient for the core implementation.

---

# Design principle

The important architectural rule is:

> The Deskbar knows about B.QS status-item models, not D-Bus protocols.

And:

> Applications provide state, icons, actions and menu structure; B.QS owns presentation.

This keeps the status area consistent with the rest of the B.QS shell:

```text
application protocol
        │
        ▼
B.QS model
        │
        ▼
Qt Widgets / BQSStyle
        │
        ▼
ShellWidget
        │
        ▼
B.QS compositor
```

The result is a modern StatusNotifierItem-compatible status area with BeOS-like presentation, while keeping the implementation clean, renderer-independent, and suitable for both modern development machines and the SPARC/XVR target.
