# B.QS: What happens in the GPU stays in the GPU!

**B.QS** is a Wayland compositor and desktop shell inspired by **BeOS/Haiku and KDE**, designed for legacy workstations and initially targeting a **Sun Blade 2500** with a **3DLabs Wildcat 4 / XVR-1200** GPU.

The project combines the lightweight aesthetics and snappy interaction of BeOS/Haiku with desktop usability inspired by KDE and a modern Linux graphics stack. B.QS acts as both the display server and the desktop shell in a single process, using a damage-driven **OpenGL 1.3 fixed-function** rendering architecture instead of demanding modern shader pipelines.

---

## Desktop

The desktop is a background colour or image; applications you want at hand are
pinned to the Deskbar instead of lying on it (see Pinned applications). Click the
desktop and right-click it, or press Menu / Shift+F10 there, for the desktop
menu: Applications, Desktop Settings, the Desktop folder, Home, Terminal and
Show Desktop. **Super+D** hides the
visible windows; pressing it again restores them and their focus. **Print**
saves a screenshot of every display to your Pictures folder.

**Alt+Tab** raises the previous visible window. Keep Alt held and press Tab
again to cycle through visible windows in recent-focus order. **Alt+Shift+Tab**
cycles in reverse.

## Preferences

Settings are applications of their own, as in Haiku - windows with a tab, in
the Deskbar, stacked like any other:

- **Desktop** (`bqs-desktop-settings`): background colour, image (Centered,
  Stretched or Scale to fit) and the icon theme. Nothing changes until Apply;
  Revert returns to what is applied.
- **Displays** (`bqs-display-settings`): resolution, refresh rate, UI scale and
  the layout of the displays. Apply previews the configuration, and B.QS
  reverts it after 15 seconds unless Keep confirms it - also when Displays is
  closed or crashes.

Find them in the launcher under Settings, or by searching for what they set
("wallpaper", "resolution"). B.QS owns the state: the applications read it and
ask for changes over the session bus (`org.bqs.Desktop`, `org.bqs.Displays`;
see `settings/SettingsBus.hpp`), and a second start raises the open window.

Desktop settings live in `~/.config/bqs/desktop.ini`
(`BQS_DESKTOP_SETTINGS_FILE` overrides it). The icon theme is the one chosen in
Desktop, else `$BQS_ICON_THEME`, else Breeze (the package depends on it),
Papirus, Oxygen, Adwaita or Tango, whichever is installed. Images are limited to
16 megapixels; a missing one falls back to the colour. Opaque fullscreen clients
keep the compositor's exclusive path, which skips the backdrop and icons.

---

## Running application actions

Right-click a running application in the Deskbar to show or hide individual
windows by title, show or hide all windows in that application group, or close
the app. Hidden windows remain listed. Close app sends normal close requests to
all grouped windows, allowing the application to prompt about unsaved work.

The menu updates as windows change and scrolls when the group exceeds the
screen height. After selecting a Deskbar row, Menu or Shift+F10 opens its menu;
arrow keys select actions, Enter activates them, and Escape dismisses the menu.

## Pinned applications

**Pin to Deskbar** keeps an application in the Deskbar whether or not it is
running: pin it from its running row's menu, or right-click it in the launcher
(Menu or Shift+F10 on the selected one), whose menu also has Open. Pinned
applications come first, in the order they were pinned. A pin with nothing
running has no window-list arrow and starts the application when clicked; once
it runs, its windows gather in that same row. Pins are kept in
`~/.config/bqs/deskbar.ini` (`BQS_DESKBAR_SETTINGS_FILE` overrides it). A pin
for an application that is uninstalled is kept but not shown, and comes back
with it.

---

## Displays

Open **Displays** from the Deskbar launcher (search for “Displays” or “resolution”).
Select a monitor - in the layout picture or the list - to change its resolution, refresh rate, UI scale/DPI, position, enabled
state, or primary status. The primary display contains the Deskbar. Windows can
span displays; maximize and fullscreen use the window's display, and a Wayland
client can explicitly choose its fullscreen output.

Positions use logical desktop pixels and may be negative. **Arrange left to
right** lays out enabled displays without overlap. UI DPI controls text and
control scaling: 96 DPI is 100%, 144 DPI is 150%, and 192 DPI is 200%. Physical
monitor DPI is shown separately when the connector reports its dimensions.

**Apply** previews the entire setup for 15 seconds. **Keep** saves it; **Revert**,
closing the Displays window, or letting the timer expire restores the previous
setup - the timer runs in B.QS, so it fires even if Displays has crashed. At least one display must stay enabled. B.QS rejects unsupported
mode/refresh combinations and overlapping display rectangles. Confirmed settings
are stored in `~/.config/BQS/B.QS.conf` (`BQS_SETTINGS_FILE` overrides the path),
and restored only when they match the connected displays and available modes.

For local development, each nested display has its own window:

```sh
./build/bqs --outputs 2 --size 1000x760 --display-settings
```

`--display-settings` starts Displays once B.QS is up. Both preference
applications are built next to `bqs` and found there.

Nested resolution changes resize the corresponding host window; its host session
controls the physical monitor refresh. Resizing a host window updates the virtual
display and moves subsequent displays to keep them apart. Closing a nested output
moves its windows onto a remaining display. Closing the last enabled output exits
B.QS.

With `--kms`, conventional DRM drivers use a separate GBM swap chain and page
flips for each connected connector, with compatible, distinct CRTCs. Connect the
monitors before starting B.QS: physical connector hotplug currently requires a
restart. Wildcat retains its existing native-swap backend and the single output
currently exposed by its driver; on it, Displays changes the resolution (about a
second of black), reverts on its timer, and keeps what Keep confirms.
Multi-output native DRM scanout still needs hardware validation; local testing
uses nested outputs and leaves the Blade available for other work.

The headless suite includes display validation, failed-modeset recovery,
persistence, timeout reversion, geometry, placement, and settings-widget checks.
The graphical integration test runs a real Wayland client across two outputs,
including framebuffer comparisons:

```sh
cmake --build build
ctest --test-dir build --output-on-failure
QT_QPA_PLATFORM=xcb dbus-run-session -- ./build/tests/tst_multidisplay
```

---

## Project Goals

- **BeOS/Haiku & KDE Inspired Shell**  
  Blend the clean visual identity and immediate responsiveness of BeOS/Haiku (yellow title tabs, bevelled frames, click-to-focus/raise) with desktop workflow ideas from KDE in the Deskbar, menus, and system status areas.

- **Unified Server and Shell**  
  Provide a self-contained Wayland compositor and desktop environment in a single process. B.QS is not a shell running on top of Weston, Sway, or Mutter—it directly manages outputs, seats, surfaces, and the desktop UI.

- **Legacy-Friendly OpenGL 1.3 Compositing**  
  Keep the compositor renderer compatible with legacy fixed-function hardware. Drawing relies strictly on simple textured quads, scissoring, and standard alpha blending. No shaders, GLSL, Vulkan, QML, Qt Quick, QRhi, or QSG.

- **Qt 6 Widgets & Native `BQSStyle`**  
  Build the shell UI and decorations with C++ and Qt 6 Widgets (`QPainter` into raster backing stores). Provide a standalone `BQSStyle` Qt plugin based on Haiku's control metrics so that Qt 6 applications across the session share the same look and feel.

- **Native Wayland First**  
  Focus primarily on native Wayland clients (`xdg-shell`, `wl_shm`). Use `linux-dmabuf` and EGLImage imports for zero-copy GPU buffer sharing with Mesa/Gallium, avoiding unnecessary VRAM-to-RAM copies.

- **Games as First-Class Citizens**  
  Treat gaming as an essential workload. Support SDL2/SDL3 + OpenGL games natively over Wayland/EGL with zero-copy windowed presentation, borderless fullscreen, and true **exclusive fullscreen with real DRM/KMS hardware mode switching** (e.g. 640×480 or 800×600).

- **Seamless X11 Compatibility**  
  Support legacy X11 applications via rootless XWayland. An integrated X window manager (XWM) decorates, stacks, and focuses X11 surfaces seamlessly alongside native Wayland windows, preserving accelerated GLX/DRI3 performance.

- **Damage-Driven Performance & Low Latency**  
  Optimize aggressively for legacy bus and memory bandwidth limits: redraw only damaged regions, scissor paint operations, cull fully occluded windows, and upload only dirty rectangles for `wl_shm` surfaces. When the desktop is idle, no frames are composited.

- **Portable Core with Optional XVR-1200 Acceleration**  
  Keep the core compositor and shell architecture fully portable across standard GL, EGL, and DRM/KMS interfaces, while providing **optional XVR-1200-specific paths** (such as direct scanout leases and presentation ioctls via `xvr-1200-drm`) to deliver the best possible experience and lowest latency on a Sun Blade 2500.
