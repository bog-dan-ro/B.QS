# B.QS

**B.QS** is a Wayland compositor and desktop shell inspired by **BeOS/Haiku and KDE**, designed for legacy workstations and initially targeting a **Sun Blade 2500** with a **3DLabs Wildcat 4 / XVR-1200** GPU.

The project combines the lightweight aesthetics and snappy interaction of BeOS/Haiku with desktop usability inspired by KDE and a modern Linux graphics stack. B.QS acts as both the display server and the desktop shell in a single process, using a damage-driven **OpenGL 1.3 fixed-function** rendering architecture instead of demanding modern shader pipelines.

---

## Desktop

Right-click the desktop and choose **Desktop settings…**, or search for
**Desktop** in the Deskbar launcher. Set a background color, browse for an image,
and choose **Centered**, **Stretched**, or **Fit (keep proportions)**. Centered
keeps the image's original size; oversized images are cropped. Fit leaves the
background color around the image. Apply saves the settings immediately; Close
discards unapplied edits. Defaults resets the controls; Apply saves the reset.
The settings title bar supports dragging and closing. Browse folders with a
double-click, Enter, or Open; choose an image and Apply to save it.

Desktop icons show Home and the contents of your XDG Desktop folder, on the
primary display. Use **Add shortcut** to copy an installed application's launcher
there. Manage files and remove shortcuts with **Open Desktop folder** in the
desktop menu. Double-click an icon, or click the desktop and use arrows and Enter.
Menu / Shift+F10 opens the desktop menu. The menu also offers Home and Terminal.
**Super+D** hides visible windows; pressing it again restores those windows and
their previous focus. Windows that were already minimized stay minimized.

The same background is placed independently on each display. Preferences live
in `~/.config/bqs/desktop.ini` (`BQS_DESKTOP_SETTINGS_FILE` overrides the path).
Missing images fall back to the saved color. Images are limited to 16 megapixels.
File opening uses `xdg-open`; Terminal uses `x-terminal-emulator`.
File icons use MIME types when the theme provides them, with distinct folder
and document fallbacks when a theme or its image loader is unavailable.

Wallpaper scaling is cached. Icons use filesystem notifications, with no polling
or animation. Only damaged desktop pixels exposed around opaque windows are
drawn. Opaque fullscreen clients retain the compositor's existing exclusive
path, which skips the background and icons altogether.

---

## Running application actions

Right-click a running application in the Deskbar to show or hide individual
windows by title, show or hide all windows in that application group, or close
the app. Hidden windows remain listed. Close app sends normal close requests to
all grouped windows, allowing the application to prompt about unsaved work.

The menu updates as windows change and scrolls when the group exceeds the
screen height. After selecting a Deskbar row, Menu or Shift+F10 opens its menu;
arrow keys select actions, Enter activates them, and Escape dismisses the menu.

---

## Displays

Open **Displays** from the Deskbar launcher (search for “Displays”). Select a
monitor to change its resolution, refresh rate, UI scale/DPI, position, enabled
state, or primary status. The primary display contains the Deskbar. Windows can
span displays; maximize and fullscreen use the window's display, and a Wayland
client can explicitly choose its fullscreen output.

Positions use logical desktop pixels and may be negative. **Arrange left to
right** lays out enabled displays without overlap. UI DPI controls text and
control scaling: 96 DPI is 100%, 144 DPI is 150%, and 192 DPI is 200%. Physical
monitor DPI is shown separately when the connector reports its dimensions.

**Apply** previews the entire setup for 15 seconds. **Keep changes** saves it;
**Revert**, Escape, closing the panel, or letting the timer expire restores the
previous setup. At least one display must stay enabled. B.QS rejects unsupported
mode/refresh combinations and overlapping display rectangles. Confirmed settings
are stored in `~/.config/BQS/B.QS.conf` (`BQS_SETTINGS_FILE` overrides the path),
and restored only when they match the connected displays and available modes.

For local development, each nested display has its own window:

```sh
./build/bqs --outputs 2 --size 1000x760 --display-settings
```

Nested resolution changes resize the corresponding host window; its host session
controls the physical monitor refresh. Resizing a host window updates the virtual
display and moves subsequent displays to keep them apart. Closing a nested output
moves its windows onto a remaining display. Closing the last enabled output exits
B.QS.

With `--kms`, conventional DRM drivers use a separate GBM swap chain and page
flips for each connected connector, with compatible, distinct CRTCs. Connect the
monitors before starting B.QS: physical connector hotplug currently requires a
restart. Wildcat retains its existing native-swap backend and the single output
currently exposed by its driver. Multi-output native DRM scanout and the new
Wildcat display settings still need hardware validation; local testing uses
nested outputs and leaves the Blade available for other work.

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
