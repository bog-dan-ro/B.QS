# B.QS

**B.QS** is a Wayland compositor and desktop shell inspired by **BeOS/Haiku and KDE**, designed for legacy workstations and initially targeting a **Sun Blade 2500** with a **3DLabs Wildcat 4 / XVR-1200** GPU.

The project combines the lightweight aesthetics and snappy interaction of BeOS/Haiku with desktop usability inspired by KDE and a modern Linux graphics stack. B.QS acts as both the display server and the desktop shell in a single process, using a damage-driven **OpenGL 1.3 fixed-function** rendering architecture instead of demanding modern shader pipelines.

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
