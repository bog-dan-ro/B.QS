# B.QS

**B.QS** is a BeOS/Haiku-inspired Wayland shell/compositor designed for legacy-capable hardware, initially targeting a **Sun Blade 2500** with an **XVR-1200** GPU.

The project aims to reproduce the **look & feel and interaction philosophy of BeOS/Haiku**, while using a modern Wayland-based graphics stack and a deliberately simple rendering architecture compatible with **OpenGL 1.3 fixed-function hardware**.

B.QS is intended to be both the **Wayland compositor/server** and the **desktop shell**. It does not run on top of Weston, Sway, Mutter, KWin, or another compositor.

---

## Current development build

The current implementation covers Phases 1 to 3: the Wayland server itself, a window manager with BeOS/Haiku-style decorations, and the desktop shell. It uses a C++ OpenGL 1.3 compatibility renderer and does not use QML, Qt Quick, QSG, QRhi, or shaders.

**Phase 1** brings up one output, `wl_shm`, stable `xdg-shell` and pointer/keyboard forwarding.

**Phase 2** adds the window manager and the frame:

- a yellow BeOS/Haiku title tab with a close widget, a zoom widget and an elided title, painted with `QPainter` and cached until the title, focus or tab width changes;
- a bevelled frame drawn entirely as solid rectangles, so it costs no texture memory and can follow a drag at frame rate;
- click-to-focus and click-to-raise, with the active window's tab yellow and inactive tabs grey;
- move by dragging the tab, resize from any border or corner, with the matching resize cursors;
- immediate compositor-side interactive resize: the frame takes its new geometry at once and the client is reconfigured at most once per composited frame, with the still-current buffer pinned to the edges the drag is not moving;
- server-side decoration negotiation (`xdg-decoration`), so clients that support it stop drawing their own frames;
- maximize/restore through the zoom widget and through the client's own `set_maximized` request.

**Phase 3** adds the shell, as Qt Widgets composited into compositor-owned layers rather than as Wayland clients:

- a Deskbar docked top right: the B.QS logo as its start button, a clock, and one row per window that activates it when clicked;
- the desktop, with a context menu on the right button;
- the Be menu: the applications B.QS found on this system, launched into the session's own environment, and *Quit B.QS*;
- shell-drawn menus with hover, press-drag-release and keyboard navigation. `QMenu` is not used: a compositor's own menus must never become windows of the host session, so `shell/ShellWidget` marks its widget trees `WA_DontShowOnScreen` and pulls their pixels out with `QWidget::render()`;
- session environment ownership: a launched client is told which Wayland display to use and which toolkit backend to pick, rather than inheriting the host's.

**Phase 4** turns the renderer into a damage-driven one:

- capability detection, as `RendererCaps`: arbitrary texture sizes, rectangle textures, the maximum texture size, and whether the platform reports a buffer age. `BQS_FORCE_POT=1` pretends the first is missing, so the XVR-1200's padded-texture path can be exercised on hardware that has it;
- surfaces and images that do not fit an arbitrary texture size go into padded power-of-two textures with adjusted texture coordinates;
- damage regions, pulled rather than pushed: the window manager, each window and the shell accumulate what they dirtied, and the compositor collects the regions when it composites, so a commit and a move in the same event-loop iteration cannot be attributed to the wrong frame;
- a frame is bounded by a repaint region. Every draw is issued once per damage rectangle it intersects, with the scissor set to that rectangle, so a static desktop costs nothing and an animation costs its own area;
- the repaint region is derived from the real buffer age (`EGL_EXT_buffer_age` or `GLX_EXT_buffer_age`, resolved at run time so that neither is a build dependency). Without an age the whole output is repainted, and the first frames after a resize repaint fully anyway, because one full frame only initialises one buffer of the swap chain;
- `wl_shm` partial uploads: only the damaged rectangles reach `glTexSubImage2D`, straight out of the client's memory when its format already matches, converted one rectangle at a time when it does not;
- occlusion: a window whose decoration and client area are entirely covered by opaque pixels above it is not drawn. Only provable opacity counts - B.QS's own frame, a shell layer, and a client buffer without an alpha channel.

**Phase 5** makes accelerated clients work:

- `zwp_linux_dmabuf_v1`, implemented by B.QS itself. Qt's compositor can only take an accelerated buffer through `EGL_WL_bind_wayland_display`, which Mesa has removed along with `wl_drm`, so without this there is no accelerated path at all on a current Mesa. Version 4 including the feedback interface, because that is how a client learns which DRM device to render on;
- import rather than copy: the client's dma-buf becomes an EGLImage bound to a texture name, so composition samples the memory the client rendered into. Nothing is read back;
- `zxdg_output_manager_v1`, which toolkits ask for. `wp_viewporter` is deliberately not advertised - see [`requirements.md`](requirements.md);
- buffer age was already done in Phase 4; swap-with-damage is not reachable while Qt owns the swap, and waits for the DRM/KMS backend.

Tested with `weston-simple-egl` and with an SDL2 client drawing through legacy fixed-function OpenGL, both windowed, both zero-copy, on an AMD GPU through a nested weston host.

**Phase 7** adds X11 compatibility, which means being the window manager inside XWayland:

- `platform/XWaylandServer` starts Xwayland on a socket pair of its own and learns the display number it picked; the shell then hands that display to everything it launches;
- `compositor/XWaylandManager` is the XWM: it composite-redirects the root, associates each X window with the Wayland surface Xwayland made for it, reads the title, the size hints, the protocols and the window type, and answers configure requests, `_NET_WM_STATE`, focus and close;
- an X11 window reaches the window manager as an `XShellSurface`, so it is stacked, focused, placed, decorated and resized by exactly the same code as a Wayland one. That is what `wm/ShellSurface` is for: the window manager no longer knows which protocol a window came from;
- override-redirect windows - menus, tooltips, drag icons - are drawn where the client put them and never decorated;
- accelerated GLX goes through DRI3 and `zwp_linux_dmabuf_v1` into the same zero-copy import as a native client, with no extra work in the compositor.

Verified with `xterm` (title, keyboard input, move, resize, close through `WM_DELETE_WINDOW`) and with `glxgears` on an AMD GPU: 60 fps windowed, vsync-limited by the host rather than by fill. The four XWayland requirements that are easy to miss - and that each fail silently - are written down in [`requirements.md`](requirements.md).

`BQS_XWM_DEBUG=1` traces the X window manager, and `BQS_NO_XWAYLAND=1` leaves X11 out entirely.

`BQS_DAMAGE_DEBUG=1` logs the damage and repaint region of every frame, and `BQS_FULL_REPAINT=1` turns the whole optimisation off.

The colours and metrics of all of this are measured rather than invented; see [`reference/README.md`](reference/README.md) for the sampled values and the files they came from.

Build and run it on a Wayland workstation with:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
QT_QPA_PLATFORM=wayland ./build/bqs --wayland-socket-name bqs-0
```

Then connect a native Wayland client from another terminal:

```sh
WAYLAND_DISPLAY=bqs-0 weston-simple-shm
```

Use `QT_QPA_PLATFORM=xcb` instead when nesting the compositor in an X11 session. Applications started from the Be menu need no environment of their own: B.QS sets one for them.

B.QS takes no options beyond `--wayland-socket-name`, which names the socket it serves on; without it Qt picks the first free `wayland-N`. The rest is environment:

| Variable | Effect |
| --- | --- |
| `QT_QPA_PLATFORM` | `wayland` or `xcb`, depending on the session B.QS is nested in. Nothing else is needed: the nested output is always one compositor pixel per host pixel, whatever the host's scale factor is. |
| `BQS_DAMAGE_DEBUG=1` | Log every frame's damage and repaint region. A static desktop should produce no frames at all. |
| `BQS_FULL_REPAINT=1` | Repaint the whole output every frame, to tell a damage bug from a drawing bug. |
| `BQS_FORCE_POT=1` | Pretend the GPU has no arbitrary texture sizes, exercising the XVR-1200's padded-texture path. |
| `BQS_XWM_DEBUG=1` | Trace the X window manager. |
| `BQS_NO_XWAYLAND=1` | Do not start XWayland at all. |
| `BQS_PRESENT_TIMING=1` | KMS wall-clock diagnostics every 120 frames, separated by output size and direct/GL path: render (including `glFinish` and presentation-copy ioctl), EGL swap, and worst total. Adds no GPU synchronization; does not measure time outside `renderFrame`. |

`WAYLAND_DISPLAY` is not one of them: it is what a *client* uses to find B.QS, and setting it for B.QS itself only confuses the host connection. Use `--wayland-socket-name` to choose the name clients will use.

Known gaps at the end of Phase 7, all of them deliberately left to a later phase:

- a surface larger than one texture is clamped rather than tiled;
- the dma-buf client buffer integration uses Qt private API, which ties B.QS to a Qt patch version; the DRM/KMS backend will not need it;
- `wp_viewporter` and surface scaling are not implemented;
- Phase 6 is not done: there is no DRM/KMS backend, so no real output mode switching, no direct scanout and no exclusive fullscreen. `_NET_WM_STATE_FULLSCREEN` and `xdg_toplevel.set_fullscreen` are declined with a configure rather than honoured, and the legacy mode-change bridge waits on that policy;
- the XWM has no clipboard, no drag and drop between X11 and Wayland, and does not restack X windows (it does not need to: input goes to the Wayland surface);
- the windowed Quake II/III benchmark could not be run here: those builds are sparc64, for the blade. `glxgears` stands in on this machine;
- subsurfaces are not composited, and popups are always drawn above every window rather than above their own parent;
- a client that does not implement `xdg-decoration` (weston-terminal, for instance) still draws its own frame inside the B.QS one;
- dragging the tab of a maximized window moves it without unmaximizing it;
- the Deskbar lists windows rather than applications, and has no replicant tray;
- `BQSStyle` is a pure-QPainter port of the Haiku Qt style and the native Haiku `ControlLook`. It is built by default, used by the shell, and exported as a normal Qt Widgets style plugin for applications launched in the B.QS session.

---

## Project goals

- Build a complete BeOS/Haiku-inspired desktop environment on Wayland.
- Keep the compositor compatible with **OpenGL 1.3** and fixed-function hardware.
- Use **Qt 6 / C++** for the shell, window management, UI, and Wayland plumbing.
- Avoid Qt Quick, QML, QRhi, QSG, and shader-based rendering.
- Provide a custom **BeOS/Haiku-style `QStyle`** that can be used by B.QS itself and by Qt 6 Widgets applications across the desktop session.
- Support native Wayland applications first.
- Support SDL2/SDL3 + OpenGL games natively through Wayland/EGL.
- Treat windowed, fullscreen, and **exclusive fullscreen with real DRM/KMS mode switching** as first-class game modes.
- Add X11 compatibility through **XWayland**.
- Use Mesa/Gallium/DRI/EGL for accelerated rendering.
- Prefer zero-copy GPU buffer sharing through dma-buf where supported.
- Keep the renderer portable at the GL/EGL API level; add XVR-specific compositor paths only when profiling or a real hardware/API limitation justifies them.
- Optimize first for latency, memory bandwidth, damage reduction, and avoiding unnecessary copies or synchronization.
- Keep the code logically modular even though the first implementation is a single process.

---

# High-level architecture

```text
                Native Wayland clients
            ┌──────────┬──────────┬──────────┐
            │ Qt       │ GTK      │ SDL      │
            │          │          │ + EGL/GL │
            └─────┬────┴────┬─────┴────┬─────┘
                  │         │          │
                  └─────────┼──────────┘
                            │ Wayland
                            ▼
                  ┌─────────────────────┐
                  │        B.QS         │
                  │                     │
                  │ Wayland server      │
                  │ Window manager      │
                  │ BeOS-like shell     │
                  │ BQSStyle/QPainter   │
                  │ GL 1.3 compositor   │
                  └──────────┬──────────┘
                             │
                    GL / EGL / dma-buf
                             │
                        Mesa/Gallium
                             │
                    target GPU / XVR-1200


     Legacy X11
         │
         ▼
      XWayland
         │
         └──────────────► B.QS
```

B.QS is a **single executable** containing the Wayland compositor, window manager, desktop shell, decorations, UI, and final renderer.

The code should still be split into clearly defined modules so that components can be separated later if there is a concrete reason to do so.

The graphics contract is defined separately in [`requirements.md`](requirements.md). The important distinction is that **OpenGL 1.3 is the composition contract**; accelerated buffer sharing and output presentation are provided independently through EGL, Wayland and DRM/KMS facilities.

B.QS should be developable on a modern workstation through a nested backend while keeping the compositor renderer restricted to the target GL 1.3 feature set. The Sun/XVR-1200 remains the primary performance target.

---

# Core technology choices

## Language

- C++
- Qt 6

Qt 6 is already known to work reliably on the target `sparc64` system.

---

## Wayland compositor

B.QS uses:

- `QWaylandCompositor`
- Qt Wayland Compositor
- `xdg-shell`
- `wl_shm`
- `linux-dmabuf`
- Wayland seats/input
- Wayland outputs

The B.QS process itself is the **Wayland server**.

There is no separate equivalent of Xorg underneath it.

```text
Wayland client
      │
      ▼
    B.QS
      │
      ▼
GL / EGL / DRM-KMS
      │
      ▼
Mesa / Gallium / target GPU
```

## Wayland protocol and surface responsibilities

Beyond creating `xdg-shell` surfaces, B.QS owns the complete compositor-side lifecycle needed for a desktop environment, including:

- `xdg_surface` / `xdg_toplevel` configure and `ack_configure` handling
- surface commit state and buffer attach/detach
- frame callbacks
- surface/buffer damage
- opaque and input regions
- popups and transient relationships
- subsurfaces where required
- focus and activation policy
- buffer release/lifetime tracking
- cursor surfaces
- clipboard and drag-and-drop through the Wayland data-device protocols

Additional desktop protocols should be introduced as needed without dictating the renderer architecture. Likely candidates include server-side decoration negotiation, relative pointer / pointer constraints for games, idle inhibit, activation, and presentation timing.

## Platform/backend responsibilities

The platform layer is responsible for the facilities below the compositor scene:

- creation of the final EGL/OpenGL context
- nested host-window presentation during workstation development
- direct DRM/KMS modesetting and page-flip/presentation on the target machine
- game-requested exclusive fullscreen mode changes and reliable restoration of the previous desktop mode
- output discovery, modes and refresh timing
- physical keyboard/pointer input, normally through libinput or an equivalent backend
- cursor presentation policy
- session/device ownership required to access DRM and input devices
- dma-buf/EGLImage import integration

These responsibilities remain separate from WM, shell and renderer policy so that the same compositor core can run nested during development and directly on KMS on the Sun.

---

# Proposed source layout

```text
B.QS/
├── compositor/
│   ├── QWaylandCompositor integration
│   ├── xdg-shell
│   ├── wl_shm
│   ├── linux-dmabuf
│   ├── input / seat
│   └── outputs
│
├── wm/
│   ├── focus
│   ├── stacking
│   ├── workspaces
│   ├── fullscreen / maximize
│   ├── placement
│   └── BeOS/Haiku-like window management
│
├── shell/
│   ├── desktop
│   ├── Deskbar
│   ├── launcher
│   ├── menus
│   └── notifications
│
├── style/
│   └── BQSStyle : QCommonStyle
│       ├── buttons
│       ├── scrollbars
│       ├── tabs
│       ├── menus
│       ├── checkboxes / radio buttons
│       ├── metrics
│       ├── palettes
│       └── BeOS/Haiku bevels / geometry
│
├── decorations/
│   ├── BeOS/Haiku-style yellow title tabs
│   ├── borders
│   ├── resize hit-testing
│   └── server-side decorations
│
├── renderer/
│   ├── OpenGL 1.3 fixed-function renderer
│   ├── capability detection
│   ├── texture cache
│   ├── damage tracking
│   ├── clipping
│   ├── alpha blending
│   ├── wl_shm partial upload
│   └── imported-buffer texture path
│
└── platform/
    ├── backend/
    │   ├── nested Wayland/X11 development backend
    │   ├── DRM/KMS target backend
    │   ├── output modes / exclusive fullscreen
    │   └── headless test backend
    ├── EGL / EGLImage / dma-buf integration
    ├── Mesa / Gallium / DRI
    ├── input / libinput
    └── XWayland integration
```

---

# UI architecture

The shell UI should use:

- Qt Widgets
- `QPainter`
- `QImage` / raster backing stores
- Qt font/text APIs
- the same custom `QStyle` that is made available to Qt 6 Widgets applications in the desktop session

The project deliberately avoids:

```text
Qt Quick
QML
QRhi
QSG
GLSL
shader effects
```

The visual language of BeOS/Haiku is particularly well suited to CPU-side raster rendering:

- flat surfaces
- 1 px lines
- bevels
- bitmap icons
- simple text
- minimal transparency
- very little animation

The shell UI therefore does not need a modern GPU rendering pipeline.

B.QS shell widgets should be rendered into compositor-owned offscreen/raster backing stores rather than becoming ordinary top-level Wayland clients of B.QS itself:

```text
B.QS shell widget tree
        │
 QWidget / BQSStyle
        │
QPainter / raster backing store
        │
        ▼
 compositor-owned texture
        │
        ▼
 GL 1.3 final composition
```

This keeps Deskbar, desktop UI and compositor-owned decorations inside the compositor process while still reusing Qt Widgets, text, painting and style infrastructure.

For the initial implementation, the visual shell should live in the same `bqs` process for direct access to compositor/WM state and minimal IPC overhead, but it must remain a clean source-level module with a narrow interface to the rest of the compositor. This preserves the option of moving Deskbar/Desktop into a separate process later if crash isolation or independent restart becomes more valuable than the single-process design. Window decorations remain compositor/WM-owned even if the visual shell is separated in the future.

`BQSStyle` is deliberately different: it is a normal Qt style plugin/library shared by the shell and ordinary Qt 6 Widgets applications and is not private implementation detail of the shell.

---

# BQSStyle

B.QS should provide a first-class custom Qt style:

```cpp
class BQSStyle : public QCommonStyle
{
public:
    void drawPrimitive(...) const override;
    void drawControl(...) const override;
    void drawComplexControl(...) const override;

    int pixelMetric(...) const override;
    QSize sizeFromContents(...) const override;
};
```

`BQSStyle` is responsible for reproducing BeOS/Haiku-like widget visuals, metrics, geometry and style hints throughout the B.QS desktop. It should be built as a normal Qt style plugin so that ordinary Qt 6 Widgets applications can use the same BeOS/Haiku look & feel without recompilation.

It should define:

- button bevels
- scrollbar geometry
- checkbox/radio appearance
- menu appearance
- tab geometry
- widget spacing
- palettes
- control metrics
- borders
- highlight/focus appearance
- BeOS/Haiku-style visual hierarchy

The goal is not merely to skin Qt widgets with stylesheets.

The style should control geometry, metrics, painting, palettes and style hints at the `QStyle` level. Window-manager behavior and interaction policy remain responsibilities of the WM/shell rather than `QStyle`.

B.QS session startup should make `BQSStyle` the preferred Qt Widgets style for applications launched inside the session, for example through the normal Qt style/plugin selection mechanism. Qt Quick/QML uses a different styling and rendering architecture and remains outside the initial B.QS UI requirement.

The port copies Haiku's exact tint arithmetic, default palette roles, control metrics and layered frame/gradient rules into QPainter. It does not link Haiku's `InterfaceKit`. Build the visual gallery and capture a deterministic offscreen reference with:

```sh
cmake -S . -B build -G Ninja -DBQS_BUILD_STYLE_GALLERY=ON
cmake --build build --target bqs-style-gallery BQSStylePlugin
QT_QPA_PLATFORM=offscreen ./build/tools/stylegallery/bqs-style-gallery \
    --screenshot=/tmp/bqs-style-gallery.png
QT_QPA_PLATFORM=offscreen QT_PLUGIN_PATH="$PWD/build/plugins" \
    ./build/tools/stylegallery/bqs-style-gallery --style-plugin \
    --screenshot=/tmp/bqs-style-gallery-plugin.png
```

---

# Window decorations

B.QS should use compositor-controlled, BeOS/Haiku-inspired server-side window decorations.

The characteristic title tab should be rendered by the compositor/shell rather than delegated to each client.

Conceptually:

```text
        ┌──────── yellow title tab ────────┐
        │                                  │
┌───────┘                                  │
│                                          │
│              client surface              │
│                                          │
└──────────────────────────────────────────┘
```

B.QS owns:

- title tab
- frame
- borders
- resize regions
- window placement
- focus
- stacking
- maximize/fullscreen behavior

The Wayland client supplies the application surface.

---

# Renderer

The final compositor renderer is a custom **OpenGL 1.3 fixed-function renderer**.

It should not depend on shaders.
The renderer should use standard GL/EGL interfaces and remain independent of the GPU model. There is no XVR-specific renderer path initially. Hardware-specific compositor code is introduced only when profiling or a real hardware/API limitation proves it necessary; implementation details such as BO placement, DMA, cache management and upload mechanics should normally remain in Mesa/Gallium/kernel drivers.

The detailed minimum graphics contract is documented in [`requirements.md`](requirements.md).


The renderer should expose a deliberately small internal API, conceptually similar to:

```cpp
drawTexture(texture, srcRect, dstRect, opacity);
drawSolidRect(rect, color);
setClip(region);
```

Core responsibilities:

- texture management
- surface composition
- clipping/scissoring
- alpha blending
- damage tracking
- partial texture updates
- window stacking
- output composition

Typical fixed-function operations include:

```cpp
glBindTexture(...);
glTexSubImage2D(...);

glEnable(GL_BLEND);
glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

glBegin(GL_QUADS);
/* vertices / texture coordinates */
glEnd();
```

Wayland buffers generally use premultiplied alpha, so the expected compositor blend mode is typically:

```cpp
glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
```

---

# Shell rendering path

The BeOS/Haiku-like shell itself can be rendered using `QPainter`.

```text
QPainter
   │
   ▼
QImage / backing store
   │
   ▼
OpenGL texture
   │
   ▼
B.QS GL 1.3 renderer
   │
   ▼
GL / EGL backend
   │
   ▼
Mesa / target GPU
```

This keeps complex 2D UI drawing out of the GL renderer.

The GL renderer remains intentionally dumb and predictable.

---

# Native Wayland application path

For ordinary software-rendered Wayland clients:

```text
application
    │
  wl_shm
    │
    ▼
   B.QS
    │
texture upload
    │
    ▼
GL 1.3 compositor
```

`wl_shm` should be supported from the beginning and provides the simplest compatibility path.

---

# Accelerated Wayland application path

The target graphics stack already uses:

- Mesa
- Gallium
- DRI
- EGL

The preferred accelerated path is:

```text
application
      │
 OpenGL / EGL
      │
 Mesa/Gallium
      │
  GPU buffer
      │
   dma-buf
      │
      ▼
    B.QS
      │
 dma-buf import
      │
      ▼
GL texture / GPU resource
      │
      ▼
 final composition
```

The goal is to avoid:

```text
VRAM
 ↓
RAM
 ↓
VRAM
```

and instead share GPU buffers directly whenever the Mesa/EGL driver stack supports it. The compositor should use standard dma-buf/EGLImage-style import interfaces; translation to XVR-native BOs is a driver responsibility. OpenGL 1.3 defines the composition operations, while dma-buf import is a separate EGL/driver capability.

---

# Interactive performance policy

B.QS should prioritize perceived latency and avoiding unnecessary work.

Interactive move/resize should not block window geometry on the client producing a newly repainted buffer. During resize, B.QS may immediately update compositor geometry using the most recent committed client buffer, while coalescing `xdg_toplevel.configure` events to a sensible frame cadence. When the client commits a buffer matching the new size, it replaces the temporary scaled/cropped presentation.

The renderer should be damage-driven:

```text
no damage
    → no redraw

small visible damage
    → redraw only required regions

wl_shm damage
    → upload only affected texture regions when practical
```

Fully occluded surfaces should not be drawn. Static desktop frames should not be continuously recomposed without a reason. Avoiding unnecessary synchronization is preferred over forcing the driver idle.

For suitable fullscreen opaque accelerated surfaces, the DRM/KMS backend should support direct scanout so that games can bypass composition when no shell element must be drawn above them.

For accelerated games running in a window, B.QS should preserve the GPU-buffer path end-to-end: the client renders into a GPU buffer, the compositor imports that buffer, and composition consists of sampling it as a texture. A windowed game must not fall back to GPU -> RAM -> GPU copies merely because it is not fullscreen.

---

# Game presentation modes

B.QS treats game presentation as three distinct first-class modes:

```text
Windowed
    GPU buffer -> import -> one composited surface in the desktop scene

Fullscreen at desktop mode
    current desktop KMS mode
    -> direct scanout when possible
    -> otherwise normal fullscreen composition

Exclusive fullscreen
    requested game resolution/refresh
    -> real DRM/KMS mode switch
    -> direct scanout when possible
    -> restore previous desktop mode on exit
```

**Exclusive fullscreen is a first-class B.QS feature.** If a game requests `640x480`, `800x600`, or another supported hardware mode, B.QS should be able to switch the output to that real KMS mode instead of always scaling the game into the desktop resolution. Scaling/composited fullscreen remains a fallback when the requested mode cannot be used.

Because normal Wayland fullscreen semantics do not by themselves define physical output modesetting, B.QS may expose a small compositor-specific exclusive-fullscreen protocol and provide integration/compatibility bridges for SDL and XWayland as needed. Output mode selection, modesetting, rollback, and restore are responsibilities of the DRM/KMS platform backend rather than the GL 1.3 renderer.

If the fullscreen client exits or disconnects unexpectedly while B.QS is still running, the compositor should restore the previously active desktop mode automatically.

---

# SDL2 / SDL3 games

SDL2 and SDL3 support native Wayland backends.

This means compatible games do not need XWayland.

Preferred path:

```text
Quake / SDL game
       │
     SDL2/3
       │
 Wayland backend
       │
      EGL
       │
 Mesa/Gallium
       │
    XVR-1200
```

The application's window is simultaneously represented as a native Wayland surface:

```text
SDL application
      │
   Wayland
      │
      ▼
    B.QS
```

Games such as Quake-derived engines using SDL and legacy OpenGL are therefore natural test cases for B.QS.

The compositor's own OpenGL context and the application's OpenGL context are independent, even though both use the same Mesa/Gallium/XVR stack.

SDL integration should eventually expose B.QS exclusive-fullscreen mode requests so native Wayland games can request a real output resolution change rather than relying only on compositor scaling.

---

# X11 compatibility

X11 compatibility should be added through **XWayland**.

XWayland is not part of the core rendering architecture and is not required for native Wayland applications.

```text
legacy X11 application
          │
          ▼
       XWayland
          │
      Wayland
          │
          ▼
         B.QS
```

For accelerated GLX applications, the intended path is conceptually:

```text
legacy GLX game
      │
      ▼
 Mesa / DRI3
      │
      ▼
 XVR GPU buffer
      │
      ▼
   XWayland
      │
      ▼
     B.QS
```

XWayland should be treated purely as a compatibility layer.

B.QS must also provide the compositor-side XWM bridge required to manage XWayland windows: map/unmap, focus, transients, fullscreen/maximize state, titles and the relevant EWMH/ICCCM state, plus clipboard integration where appropriate. XWayland itself should not dictate native Wayland window-management policy.

For legacy games, the XWayland compatibility layer should preserve accelerated GLX/DRI3/Present buffer transport and bridge supported legacy fullscreen/mode-change intent into the B.QS exclusive-fullscreen policy where practical. The compatibility path must not require a CPU readback/re-upload of each game frame.

Native Qt, GTK, SDL2, SDL3, and other Wayland-aware applications should connect directly to B.QS.

---

# Buffer types

B.QS should initially understand two major classes of client buffers.

## `wl_shm`

For software-rendered clients:

```text
wl_shm buffer
     │
     ▼
CPU memory
     │
     ▼
glTexSubImage2D()
     │
     ▼
compositor texture
```

This is the simplest path and should be implemented first. It is also a first-class performance path for Qt Widgets and other raster applications: B.QS should honor buffer damage and use partial texture uploads rather than re-uploading the complete surface whenever possible.

## dma-buf

For accelerated clients:

```text
GPU buffer
    │
 dma-buf
    │
    ▼
 B.QS import
    │
    ▼
GPU resource / texture
```

This is the preferred high-performance path.

---

# GPU compatibility considerations

The renderer targets an **OpenGL 1.3 fixed-function composition contract**. Buffer sharing and presentation capabilities are treated separately through EGL/Wayland/DRM. See [`requirements.md`](requirements.md) for the authoritative minimum graphics contract.

The base renderer assumes:

- fixed-function pipeline
- no GLSL requirement
- textured quads / simple fixed-function geometry
- scissoring and alpha blending
- damage-driven partial updates
- no requirement for modern FBO-centric rendering

Important capabilities to probe at runtime include:

- native non-power-of-two texture support
- `GL_TEXTURE_RECTANGLE` availability
- maximum texture size
- supported upload pixel formats
- EGLImage / dma-buf import
- buffer-age / swap-with-damage support
- dma-buf modifiers where available
- direct-scanout compatibility in the DRM/KMS backend
- real DRM/KMS output mode switching and mode restoration

If arbitrary NPOT textures are unavailable, the renderer must hide that limitation using padded power-of-two textures, adjusted texture coordinates, rectangle textures when beneficial, or tiled surfaces.

The initial B.QS compositor contains no XVR-specific rendering path. The XVR-1200 is the primary optimization target, but XVR-specific compositor code should be added only if profiling demonstrates a bottleneck that cannot be solved efficiently in the Mesa/Gallium/kernel driver or expressed through standard GL/EGL/DRM interfaces.

Rule of thumb:

> If a hardware difference changes what B.QS must draw, it belongs in B.QS capability/policy code. If it changes how the GPU executes the operation, it belongs in the driver.

---

# Design principles

## 1. B.QS is the compositor

B.QS is not a shell running on Weston or another compositor.

B.QS itself is the Wayland server.

---

## 2. One process first

The initial implementation should be a single executable:

```text
bqs
```

containing:

- compositor
- window manager
- shell
- decorations
- UI
- renderer

Modules should still be cleanly separated in the source tree.

---

## 3. Qt for UI, GL for composition

Use Qt for what Qt is good at:

- widgets
- text
- input
- event loop
- image handling
- 2D painting
- styles

Use OpenGL 1.3 for the deliberately small composition workload:

- texture composition
- clipping/scissoring
- blending
- final scene rendering

Use EGL/Wayland/DRM independently for imported GPU buffers, presentation and direct scanout.

---

## 4. Avoid unnecessary modern GPU abstractions

B.QS deliberately avoids requiring:

- OpenGL 2.x/3.x
- GLES2 shaders
- GLSL
- Vulkan
- QRhi
- QSG

The renderer should remain compatible with fixed-function OpenGL hardware.

---

## 5. Native Wayland first

Priority order:

```text
1. Native Wayland
2. wl_shm
3. EGL / dma-buf accelerated clients
4. SDL2/SDL3 games
5. XWayland compatibility
```

XWayland should not dictate the architecture.

---

## 6. BeOS/Haiku-inspired interaction, not merely appearance

B.QS should reproduce more than colors and icons.

Important areas include:

- window tab geometry
- Deskbar behavior
- desktop interaction
- menus
- focus behavior
- workspaces
- consistent widget metrics
- restrained visual effects
- predictable and immediate UI behavior

---

## 7. Games are first-class desktop workloads

B.QS must keep accelerated games fast both fullscreen and windowed. Windowed rendering should remain zero-copy/import-based whenever possible, and exclusive fullscreen must support real output mode changes rather than being limited to scaling into the desktop mode.

Direct scanout and exclusive KMS modesetting are output/backend facilities; they do not increase the OpenGL requirement of the compositor renderer.

---

## 8. Generic API surface, target-specific optimization only when justified

Development should be possible on a modern Mesa-capable workstation using the same GL 1.3 renderer and a nested backend. The target GPU must not leak into compositor/WM/shell policy.

The XVR-1200 remains the primary optimization target. Because its kernel and Mesa/Gallium drivers are under project control, hardware-specific upload, BO, DMA and synchronization optimizations should preferentially live in those drivers. B.QS-specific XVR paths are a last resort for optimizations that standard interfaces cannot express.

---

# Initial implementation milestones

A practical development order could be:

```text
Phase 0
├── validate the B.QS minimum graphics contract
├── create nested development output on a modern workstation
├── create GL 1.3 compatibility context
├── capability probe / diagnostics
└── basic headless or smoke-test path

Phase 1
├── start QWaylandCompositor
├── create one B.QS output
├── accept wl_shm clients
├── display xdg-shell surfaces
└── basic keyboard/mouse input

Phase 2
├── stacking
├── focus
├── move/resize
├── immediate compositor-side interactive resize
├── basic BeOS/Haiku window frame
└── yellow title tab

Phase 3
├── BQSStyle Qt plugin
├── make BQSStyle available to Qt 6 Widgets applications
├── Deskbar
├── desktop
├── launcher
└── basic menus

Phase 4
├── custom GL 1.3 renderer
├── texture cache
├── damage regions
├── clipping / occlusion
├── wl_shm partial uploads
└── damage-driven presentation

Phase 5
├── EGLImage / dma-buf import
├── accelerated Wayland clients
├── buffer-age / swap-with-damage where supported
├── SDL2/SDL3 OpenGL windowed testing
└── verify zero-copy/import path for windowed games

Phase 6
├── DRM/KMS target backend
├── output mode enumeration / selection
├── exclusive fullscreen protocol/policy
├── real game-requested KMS mode switching
├── restore desktop mode on fullscreen exit/disconnect
├── fullscreen direct scanout
├── XVR-1200 validation and profiling
├── optimize Mesa/XVR driver paths where needed
└── add B.QS-specific XVR paths only if measurements require them

Phase 7
├── XWayland
├── legacy X11 applications
├── accelerated GLX/DRI3/Present testing
├── windowed Quake II/III performance benchmark
└── legacy fullscreen/mode-change compatibility bridge

Phase 8
├── polish
├── workspaces
├── notifications
├── session management
└── deeper BeOS/Haiku look & feel
```

---

# Session and application environment

The `bqs` process should define the desktop session environment for applications it launches. This includes the B.QS Wayland display, Qt platform/style selection, theme resources and any compatibility variables required by native Qt/GTK/SDL clients.

The initial implementation may keep session management deliberately simple, but startup/autostart behavior and environment ownership should be explicit rather than delegated to an underlying X11 desktop.

---

# Non-goals for the first version

The first B.QS implementation does not need to solve everything.

Initially out of scope:

- shader effects
- fancy animations
- HDR
- Vulkan
- modern compositing effects
- advanced color management
- fractional scaling
- full X11 compatibility on day one
- Qt Quick/QML UI

The goal is a fast, coherent, BeOS/Haiku-inspired desktop that works well on the target hardware.

---

# Target platform

Primary target platform:

```text
Sun Blade 2500
SPARC64
XVR-1200
Mesa / Gallium / DRI
OpenGL 1.3
EGL
Qt 6
Wayland
```

Qt 6 is already confirmed to work well on the target `sparc64` environment.

Day-to-day development should also be possible on a modern Mesa-capable workstation through a nested output backend. The development GPU may expose newer OpenGL versions, but B.QS must remain within the renderer feature contract defined in [`requirements.md`](requirements.md).

---

# Project identity

**Name:** B.QS

Working interpretation:

> **BeOS/Haiku Qt Shell**

The name also deliberately looks slightly odd and technical, which is appropriate for a project combining a late-1990s desktop philosophy with a modern Wayland stack on SPARC hardware.

---

# Summary

B.QS is:

```text
Wayland server
+
compositor
+
window manager
+
BeOS/Haiku-inspired desktop shell
+
custom BeOS/Haiku Qt style
+
OpenGL 1.3 renderer
+
XWayland compatibility layer
```

all centered around a simple principle:

> Use modern Linux/Wayland infrastructure without forcing modern GPU assumptions onto hardware that does not need them. Keep the compositor API-level design generic, then optimize the XVR-1200 at the driver layer or through isolated target-specific paths only when measurements prove they are needed.
