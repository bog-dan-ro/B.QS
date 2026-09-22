# B.QS Deskbar architecture

This document defines the initial internal structure of the B.QS Deskbar.

The goal of this refactor is architectural clarity: the Deskbar should be built
from normal Qt Widgets with clear responsibilities instead of drawing and
handling everything inside a single `Deskbar::paintEvent()` implementation.

Performance-specific optimizations are intentionally out of scope here and
should be considered only after the basic structure is correct and stable.

---

# Deskbar role

The Deskbar remains a compositor-owned shell element:

```cpp
class Deskbar final : public ShellWidget
{
    ...
};
```

`ShellWidget` represents a Qt Widgets tree that belongs to the B.QS shell and
is rendered off-screen by the compositor.

The Deskbar itself is therefore the shell-level object. Its internal controls
should normally be ordinary Qt widgets rather than additional `ShellWidget`
instances.

Conceptually:

```text
B.QS shell
   │
   ▼
Deskbar : ShellWidget
   │
   ├── normal QWidget children
   ├── normal layouts
   └── normal Qt input/state handling
```

---

# Functional areas

The Deskbar is divided into three primary content areas:

```text
Deskbar
├── Start button
├── Tray / systray
└── Running applications
```

An optional Deskbar-specific drag handle may be added separately when
positioning and orientation behavior is implemented.

Conceptually:

```text
Deskbar : ShellWidget
│
├── StartButton
├── TrayWidget
├── RunningAppsArea
│   ├── RunningAppWidget
│   ├── RunningAppWidget
│   └── ...
└── DeskbarHandle        // optional / later
```

The Deskbar itself should primarily be responsible for composition of these
areas through layouts rather than manually calculating and painting all of
their geometry.

---

# Deskbar

`Deskbar` is the container and shell-facing object.

Its responsibilities include:

- owning the Deskbar child widgets;
- selecting the appropriate layout;
- handling Deskbar geometry;
- handling orientation;
- handling Deskbar location;
- coordinating future Deskbar modes if required;
- exposing the Deskbar as one compositor-owned shell element.

It should not contain application-button hit testing or tray-item painting
logic.

Example structure:

```cpp
class Deskbar final : public ShellWidget
{
    Q_OBJECT

public:
    explicit Deskbar(QWidget *parent = nullptr);

private:
    QWidget         *m_startButton;
    TrayWidget      *m_tray;
    RunningAppsArea *m_apps;
    DeskbarHandle   *m_handle = nullptr;
};
```

The exact type of the Start button may remain a standard Qt button unless
Deskbar-specific behavior justifies a dedicated class.

---

# Start button

The Start button is the entry point to the main B.QS application/menu UI.

Where possible it should use an existing Qt button class, for example:

```cpp
QPushButton
```

or:

```cpp
QAbstractButton
```

Its visual appearance is the responsibility of `BQSStyle`.

A dedicated `DeskbarStartButton` class should only be introduced if the
control needs behavior that cannot be represented cleanly by a normal Qt
button.

---

# Tray

The tray is a distinct widget:

```cpp
class TrayWidget final : public QWidget
{
    ...
};
```

Its responsibilities may eventually include:

- system tray items;
- clock;
- small shell status indicators;
- tray-specific layout and interaction.

The tray should not know how the overall Deskbar is positioned on screen.

Its parent `Deskbar` decides where the tray appears.

---

# Running applications

B.QS does not need to reproduce Haiku's application/window hierarchy 1:1.

The Deskbar represents running applications directly.

The structure is:

```text
RunningAppsArea
├── RunningAppWidget      // application A
├── RunningAppWidget      // application B
├── RunningAppWidget      // application C
└── ...
```

Each `RunningAppWidget` represents one application.

It does not permanently expose all windows belonging to that application as
nested Deskbar entries.

Window-selection behavior can be implemented separately later without changing
the basic Deskbar structure.

---

# RunningAppsArea

`RunningAppsArea` is a lightweight container for application widgets.

Its responsibilities are:

- adding application widgets;
- removing application widgets;
- maintaining their order;
- laying them out;
- adapting the layout when Deskbar orientation changes.

Example:

```cpp
class RunningAppsArea final : public QWidget
{
    Q_OBJECT

public:
    explicit RunningAppsArea(QWidget *parent = nullptr);

    void addApplication(AppId id);
    void removeApplication(AppId id);

    void setOrientation(Qt::Orientation orientation);

private:
    QBoxLayout *m_layout = nullptr;
    QHash<AppId, RunningAppWidget *> m_apps;
};
```

It should not become an application/window-management subsystem.

Application and window state remains owned by the WM/shell model.

---

# RunningAppWidget

Each running application gets its own widget.

A suitable base class is:

```cpp
QAbstractButton
```

For example:

```cpp
class RunningAppWidget final : public QAbstractButton
{
    Q_OBJECT

public:
    explicit RunningAppWidget(AppId id, QWidget *parent = nullptr);

    AppId appId() const noexcept;

private:
    AppId m_appId;
};
```

Using `QAbstractButton` provides normal Qt handling for:

- hover;
- pressed state;
- clicks;
- focus;
- enabled/disabled state;
- checked state when useful.

The visual representation should be handled through `BQSStyle` rather than
reimplementing generic button-state painting inside the widget.

Typical information associated with a running application may include:

```text
application id
application name
application icon
active/inactive state
attention/urgent state
window count
```

The exact application activation policy can be defined separately.

Possible future behavior includes:

```text
one window
    click -> activate that window

multiple windows
    click -> activate most recently used window

right click
    -> application/window actions
```

These interaction policies are intentionally not part of the initial Deskbar
layout refactor.

---

# BQSStyle

`BQSStyle` already provides the B.QS visual language.

Deskbar controls should therefore use normal Qt widget states and delegate
their appearance to the style wherever practical.

The Deskbar architecture should avoid duplicating generic control painting in
individual widgets.

Conceptually:

```text
widget
    │
    ├── state
    │   ├── hover
    │   ├── pressed
    │   ├── active
    │   └── disabled
    │
    ▼
BQSStyle
    │
    ▼
final appearance
```

Custom `paintEvent()` implementations should be reserved for genuinely
Deskbar-specific visuals that cannot be represented cleanly by the normal
style system.

---

# Deskbar positioning

`QDockWidget` should not be used for the Deskbar.

`QDockWidget` represents docking inside a `QMainWindow`, while the B.QS Deskbar
is itself part of the desktop shell managed by the compositor.

The intended relationship is:

```text
B.QS compositor / shell
        │
        ▼
     Deskbar
```

not:

```text
QMainWindow
    │
    ▼
QDockWidget
```

Deskbar positioning should therefore be controlled directly by B.QS.

The Deskbar should eventually expose concepts such as:

```cpp
enum class DeskbarLocation
{
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight,
    Top,
    Bottom
};
```

The exact list may evolve.

Changing Deskbar position may also change its orientation:

```text
corner / vertical mode
    -> vertical child layout

top or bottom bar
    -> horizontal child layout
```

Internal widgets should not need to know where on the output the Deskbar is
located.

They should react only to relevant properties such as orientation or available
space.

---

# Optional DeskbarHandle

A dedicated handle may be introduced later for user-driven repositioning.

For example:

```cpp
class DeskbarHandle final : public QWidget
{
    ...
};
```

Its responsibility would be Deskbar-specific manipulation such as:

- dragging;
- changing screen edge/corner;
- changing orientation or Deskbar mode.

The handle is conceptually part of Deskbar chrome rather than one of its three
main content areas.

It should not be implemented through `QDockWidget`.

---

# Proposed source layout

A possible source layout is:

```text
shell/
└── deskbar/
    ├── Deskbar.h
    ├── Deskbar.cpp
    ├── TrayWidget.h
    ├── TrayWidget.cpp
    ├── RunningAppsArea.h
    ├── RunningAppsArea.cpp
    ├── RunningAppWidget.h
    ├── RunningAppWidget.cpp
    ├── DeskbarHandle.h        // optional / later
    └── DeskbarHandle.cpp      // optional / later
```

A dedicated Start-button class should only be added if it acquires enough
Deskbar-specific behavior to justify one.

---

# Design principles

The initial Deskbar implementation should follow these rules:

1. `Deskbar` remains `final : public ShellWidget`.
2. The Deskbar is one compositor-owned shell element.
3. Its internal controls are ordinary Qt widgets.
4. The Deskbar should primarily be a container/layout object.
5. The Start button, tray and running-applications area are independent UI
   components.
6. There is one `RunningAppWidget` per running application.
7. B.QS does not need to duplicate Haiku's application/window hierarchy.
8. `BQSStyle` owns the visual appearance of standard control states.
9. `QDockWidget` is not used for desktop-level Deskbar positioning.
10. Deskbar location and orientation are managed by the B.QS shell/compositor.
11. Performance-specific rendering optimizations are explicitly deferred until
    the architecture is correct and stable.

---

# Initial refactor target

The immediate refactor should transform this conceptual structure:

```text
Deskbar::paintEvent()
    ├── calculate Start geometry
    ├── draw Start
    ├── calculate tray geometry
    ├── draw tray
    ├── calculate application geometry
    ├── draw applications
    └── manually handle related state/hit regions
```

into:

```text
Deskbar : ShellWidget
    │
    └── Qt layout
         ├── Start button
         ├── TrayWidget
         └── RunningAppsArea
              ├── RunningAppWidget
              ├── RunningAppWidget
              └── ...
```

The first objective is a clean Qt Widgets hierarchy with clear ownership and
responsibilities.

Optimization comes later.
