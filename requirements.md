# B.QS Requirements

This document defines the minimum graphics contract for the B.QS compositor and the capability policy used to keep the renderer portable while targeting high performance on the Sun XVR-1200.

The central rule is:

> **B.QS requires OpenGL 1.3 for composition, not for buffer sharing or display presentation.**
>
> Buffer sharing and presentation are provided independently by EGL, Wayland and DRM/KMS facilities.

B.QS should begin with standard OpenGL/EGL/Wayland/DRM interfaces. XVR-specific compositor code should only be introduced when profiling or a real hardware/API limitation demonstrates that the standard path cannot express or achieve the required behavior.

---

# B.QS minimum graphics contract

## Required OpenGL functionality

The compositor renderer requires an **OpenGL 1.3 compatibility/fixed-function implementation** with the following functionality:

- `GL_TEXTURE_2D`
- `glTexImage2D()`
- `glTexSubImage2D()`
- texture filtering and wrap state
- fixed-function textured drawing
- fixed-function color modulation
- `glEnable(GL_BLEND)`
- `glBlendFunc()`
- `glScissor()` / `GL_SCISSOR_TEST`
- viewport setup
- standard packed pixel formats required by supported client buffers

The normal alpha-compositing mode for Wayland surfaces is expected to be premultiplied alpha:

```cpp
glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
```

The renderer must not require shaders.

---

## Required for accelerated Wayland buffers

Accelerated client buffers are conceptually independent of the OpenGL version used by the compositor.

The preferred zero-copy path is:

```text
client EGL/OpenGL
      │
      ▼
   GPU buffer
      │
   dma-buf
      │
      ▼
EGLImage import
      │
      ▼
GL texture/resource
      │
      ▼
B.QS composition
```

For this path, B.QS requires:

- `EGL_KHR_image_base`
- `EGL_EXT_image_dma_buf_import`
- `EGL_EXT_image_dma_buf_import_modifiers` (for the modifier lists a client needs to allocate a buffer the compositor can read)
- `GL_OES_EGL_image`
- `EGL_EXT_device_query` together with `EGL_EXT_device_drm_render_node`, to name the DRM device a client should allocate on

and it must implement `zwp_linux_dmabuf_v1` itself, including the version 4
feedback interface.

### What the XVR-1200 can and cannot do with that path — measured 2026-09-19

This diagram stays as the contract, because it is what every other GPU does and
what keeps the renderer portable. On the XVR-1200 the middle of it cannot be the
client's rendered pixels, and that is a property of the silicon, not of the
driver:

- **A colour target is split across the two Cougars; a sampled texture must be
  mirrored in both.** A Cougar asked to sample a render target holds half of it.
  This is true for any target, at any size, in any format, so *render-to-sample in
  place is impossible on this board.*
- **The target's memory is not mappable.** The private reservation sits at
  framebuffer offset `0x02000000` and the BAR0 aperture decodes only about 30 MiB.
- **No modifier can describe it.** `DRM_FORMAT_MOD_*` names a tiling; it has no way
  to say "half of this image lives in the other rasteriser".

So a `dma-buf` on this hardware cannot be the rendered storage itself. What the
hardware *does* have is an engine-side copy from the framebuffer into texture
memory — the vendor's `ICDCopyTexels`, which "copies live hardware framebuffer
contents directly into texture memory and never reads a CPU color shadow", and
whose texture-load frame performs the split-to-mirrored transform in silicon.

**What this means for B.QS: nothing changes in this document's requirements, and
one thing changes in what "zero-copy" will mean on this card.** The compositor
still imports a dma-buf through `EGLImage` and still samples a GL texture; what
crosses the boundary is a handle whose contents this driver's Mesa resolves with an
engine-side copy, instead of memory the sampler reads in place. No CPU copy and no
RAM round trip either way — which is what the performance contract below actually
asks for. Detail and evidence:
`findings/phase7_dri/w2_5_direct_import_feasibility_2026-09-19.md`.

### An accelerated client is real — measured 2026-09-19

A Wayland EGL client on the render node now draws with the geometry engine while
B.QS holds the display: `10 draws (10 triangles) on the geometry engine, 0 fell
back`, no softpipe divert, `PASS: 10 frames swapped`. It needed kernel ABI 1.59
(two live render destinations, `docs/12-buffers-and-presentation.md` §12.2.6) and
four Mesa fixes. Account:
`findings/phase7_dri/w4_render_node_native_2026-09-19.md`.

Two things this does **not** yet establish, stated plainly so the next reader does
not over-read it:

- **The client's own buffer is pixel-checked; the glass is not.** The probe reads
  the client's target back and finds the triangle, matching a softpipe reference.
  What B.QS finally scans out has not been compared against anything.
  ⚠ Frames swapped and native draws counted proved nothing here: for a while both
  looked perfect while not one DRAW had reached the kernel.
- **One accelerated client at a time.** Exactly one explicit render target may be
  bound device-wide; a second gets `-EBUSY`. Multi-client needs the per-object
  base allocator, because every target is still rebased onto the same private
  reservation offset.

**B.QS's own config is correct, and checked.** `KmsBackend.cpp` does ask
`eglChooseConfig` for `EGL_RED_SIZE 8`, which is a **minimum** — the first 8 of
the 64 matches on this driver are `XR30`/`XB30`, 10 bits per channel. But the
backend does not take the first match: it then selects the config whose
`EGL_NATIVE_VISUAL_ID` equals `kFormat` (`GBM_FORMAT_XRGB8888`), and measured on
the blade that is config [21], `rgba=8880`, `XR24`. Filtering on the scanout
format is what makes the minimums rule harmless here; a client that only passes
sizes, as the test client first did, gets `XR30` and cannot render.

### Why the compositor owns the protocol

This was measured, not assumed, on Mesa 26.1:

- **`EGL_WL_bind_wayland_display` no longer exists.** Mesa removed it along with
  `wl_drm`. It is the *only* way Qt's compositor can accept an accelerated
  client buffer, so on a current Mesa `QWaylandBufferRef` never reports anything
  but shared memory, whatever the GPU is.
- **The version 4 feedback interface is not optional.** Without `wl_drm` there is
  no other way for a client to learn which DRM device to render on. A compositor
  that advertises only version 3 leaves Mesa with `fd -1`, and the client falls
  back to shared memory with `MESA-LOADER: failed to retrieve device
  information`.
- A format table alone is not enough: the `main_device` and
  `tranche_target_device` events are what actually name the GPU.

B.QS therefore implements `zwp_linux_dmabuf_v1` version 4 in
`compositor/LinuxDmabuf`, imports the result with
`EGL_EXT_image_dma_buf_import` in `platform/DmabufImport`, and hands the buffers
to Qt's surface machinery through a client buffer integration of its own. That
integration is the one place B.QS uses Qt private API, because Qt offers no
public way to register one; see `compositor/DmabufClientBuffer.hpp`.

---

## Strongly desired presentation extensions

These are not required for correctness, but are highly desirable for minimizing memory bandwidth and unnecessary redraws:

- `EGL_EXT_buffer_age`, or `GLX_EXT_buffer_age` on an X11 development host
- `EGL_KHR_swap_buffers_with_damage`

They allow B.QS to preserve previous framebuffer contents and redraw only accumulated damage when the platform supports it.

A static desktop should ideally perform no composition work when there is no damage.

State of both, measured:

- **Buffer age works and is used.** `platform/BufferAge` resolves either
  extension at run time; without one the whole output is repainted. A full
  repaint has to cover as many frames as the swap chain is deep - four, for
  Mesa's DRI3 - because one full frame only initialises one of its buffers.
- **Swap-with-damage is out of reach in the nested backend.** Qt owns the swap
  inside `QOpenGLWindow`, so there is nowhere to pass a damage region. It
  belongs to the DRM/KMS backend, which will own presentation outright.
- **The compositor brings its own DRM/KMS backend rather than using Qt's
  `eglfs`.** That is not a preference: the Wildcat EGL publishes no
  pbuffer-capable configs, and `eglfs` requires one for `QOffscreenSurface`, so
  it cannot start on the target at all. B.QS needs window surfaces only. The
  measurement is in `findings/phase7_dri/egl_pbuffer_configs_absent_2026-09-18.md`.
- **`wp_viewporter` supports a game's independent render resolution.** Qt
  supplies the committed source crop and destination size; the renderer samples
  that crop into the destination rectangle and input stays in surface coordinates.
  SDL can therefore retain a 640x480 buffer on a larger desktop. Shared-memory
  buffers with a viewport are uploaded whole, because surface damage is no
  longer in buffer pixels. Output scale remains 1; this does not enable desktop
  fractional scaling. `zxdg_output_manager_v1` reports the logical output size.

---

## Required of the driver: do not spend a CPU waiting for the GPU

B.QS is allowed to be slower than the hardware. It is not allowed to make the
machine unusable while the hardware is busy.

A compositor submits work and then waits for it. When the engine is the
bottleneck - which it is for any large composite on this class of hardware - the
driver must wait for the ring on an interrupt, not in a delay loop. Measured on
the XVR-1200 on 2026-09-18, dragging a maximized window put 73.8% of the
compositor process inside the submit ioctl, 29.2% of it in `udelay`, while the
compositing that produced the work was 14.8%
(`findings/profile/bqs_window_move_2026-09-18.md`, gap K6 in the driver
handoff).

What B.QS needs is not a faster drag - the fill rate decides that - but that a
frame rate of 25 leaves three quarters of the CPU for everything else, instead of
consuming it in a spin. The same applies to any blocking the driver does on
B.QS's behalf: a swap that waits for vblank, a clear that waits for a drain, a
texture upload that waits for the engine.

**The driver now does this.** `wc_ring_drain()` keeps a short spin - the engine
is usually within tens of microseconds of done, and sleeping on the first poll
costs more than it saves - and then sleeps, on the ring's completion interrupt
and on a bounded poll for the rasterizer. Measured on a 1920x1080 fill arm: the
frame rate is unchanged and the client's CPU time falls from 15.0 s to 0.65 s for
the same 15 s of drawing.

Re-profiled on the drag that opened the question - the same maximized window at
1920x1080 - the submit ioctl went from **73.8% to 14.8%** of the compositor
process and `Compositor::render` from 14.8% to 36.4%: what the compositor is
doing is now the largest thing in its own profile, and a drag at 26.7 fps leaves
three quarters of the CPU alone. This requirement is met.

What it exposes next is B.QS's own: a quarter of the drag is memory copies, the
largest of them Mesa syncing the surface texture inside the draw. Whether that is
a re-upload caused by the window moving - which the hot-path properties below
forbid - is not yet established.

## Optional capabilities

The renderer may use the following when available:

- `GL_ARB_texture_rectangle`
- `EGL_EXT_image_dma_buf_import_modifiers`
- direct-scanout-compatible dma-buf feedback/capabilities
- platform-specific partial-present facilities

These must be capability-detected at runtime and must not become unconditional renderer requirements.

---

## Explicitly not required

The base B.QS renderer must not require:

- GLSL
- OpenGL 2.x or newer
- framebuffer objects (FBO)
- vertex buffer objects (VBO)
- pixel buffer objects (PBO)
- shaders of any kind
- multisampling
- Vulkan
- QRhi
- QSG
- native non-power-of-two `GL_TEXTURE_2D` support

The renderer may use simple fixed-function vertex arrays or immediate-mode drawing according to measured performance, but neither should change the graphics contract.

---

# XWayland

X11 compatibility needs nothing from the renderer, but it does need four things
from the compositor that are easy to miss. All four were found the hard way and
are worth writing down.

- **The window manager must composite-redirect the root's subwindows.**
  `xcb_composite_redirect_subwindows(root, XCB_COMPOSITE_REDIRECT_MANUAL)` is
  what tells rootless Xwayland that presentation belongs to the compositor.
  Without it Xwayland starts, serves X clients, answers `xwininfo` - and creates
  no Wayland surface at all, so nothing is ever composited and nothing says why.
- **The window manager must clear the X border width.** Xwayland's surface for a
  redirected window covers the border too, so a client with a one-pixel border
  commits a surface two pixels larger than its window. A window manager that
  configures the window to the surface size then grows it by two pixels per
  round trip, for ever. xterm has such a border.
- **Every view needs an output.** Frame callbacks are sent per output, and
  Xwayland waits for one before drawing again, so a view with no output shows a
  single buffer and then freezes. This is not XWayland-specific, but XWayland is
  where it shows up first, because nothing else commits so rarely.
- **Surface association is still `WL_SURFACE_ID`.** Xwayland 24 sends the newer
  `WL_SURFACE_SERIAL` only when the compositor offers `xwayland_shell_v1`;
  otherwise it sends the client message the older protocol defines, to the root,
  with `SubstructureRedirect`. The message can arrive before the surface does,
  so the lookup has to be retried when a new surface appears.

An X11 client's buffers arrive by the same `zwp_linux_dmabuf_v1` path as a
native client's, so accelerated GLX through DRI3 is zero-copy without any extra
work in the compositor.

---

# Non-power-of-two textures

Native NPOT texture support is **not required**.

If arbitrary NPOT `GL_TEXTURE_2D` textures are unavailable, B.QS must handle the limitation inside the renderer using one or more of:

- padded power-of-two textures
- adjusted texture coordinates
- `GL_TEXTURE_RECTANGLE` when supported and beneficial
- tiled textures for surfaces larger than practical texture allocations

Example:

```text
client surface: 817 x 613

without NPOT:
texture:        1024 x 1024
visible UV:     817/1024 x 613/1024
```

This is a renderer policy decision because the hardware limitation changes how the compositor represents a surface.

---

# Capability policy

B.QS should distinguish between two classes of hardware differences.

## Renderer-visible capabilities

These change the compositor algorithm and therefore belong in B.QS capability detection:

```cpp
struct RendererCaps {
    bool npotTextures;
    bool textureRectangle;
    int  maxTextureSize;

    bool dmaBufImport;
    bool bufferAge;
    bool swapWithDamage;
    bool dmaBufModifiers;
    bool directScanout;
    bool outputModeSwitching;
};
```

The exact structure may evolve, but the principle should remain the same. What
`renderer/RendererCaps.hpp` carries today is the subset the renderer acts on:
`npotTextures`, `textureRectangle`, `maxTextureSize`, `bufferAge` and
`bufferImport`. The rest arrive with the phase that can honour them -
`directScanout` and `outputModeSwitching` with the DRM/KMS backend.

`BQS_FORCE_POT=1` clears `npotTextures`, so the padded-texture path the
XVR-1200 will take can be exercised on hardware that does not need it.

## Driver implementation details

These should normally remain inside Mesa/Gallium/kernel drivers:

- BO placement
- VRAM allocation strategy
- CPU mapping strategy
- DMA implementation
- upload method used by `glTexSubImage2D()`
- cache flushing
- engine synchronization
- command submission
- tiling/swizzling details
- dma-buf-to-native-BO translation

Rule of thumb:

> **If the difference changes what B.QS must draw, it belongs in B.QS. If it changes how the GPU executes the operation, it belongs in the driver.**

---

# XVR policy

The XVR-1200 is the primary optimization target, but the initial compositor renderer should contain no XVR-specific path.

The expected architecture is:

```text
                 B.QS
                  │
          OpenGL 1.3 renderer
                  │
       standard GL / EGL APIs
                  │
                Mesa
       ┌──────────┴──────────┐
       │                     │
 development GPU        XVR driver
                             │
                    XVR-specific work
```

XVR-specific compositor code should be added only if all of the following are true:

1. profiling identifies a meaningful bottleneck;
2. the bottleneck cannot be solved correctly or efficiently in the Mesa/Gallium/kernel driver;
3. standard GL/EGL/DRM interfaces cannot express the required fast path;
4. the optimization can remain isolated from compositor, WM and shell policy.

Because the XVR kernel, Mesa/Gallium and DDX drivers are under project control, optimizations should preferentially be implemented at the driver layer so that standard API calls become fast for all applications, not only B.QS.

---

# Application and game performance contract

B.QS must support the complete desktop workload, not only compositor-owned UI. The target workload includes:

- native Qt 6 Wayland applications
- native GTK Wayland applications
- SDL2/SDL3 applications and games
- accelerated EGL/OpenGL clients
- X11 applications through XWayland
- GLX games through the XWayland/DRI3/Present compatibility path where available
- games in both windowed and fullscreen modes

The performance objective is to minimize compositor overhead relative to the client workload. B.QS should never introduce a GPU -> CPU -> GPU round trip for an accelerated client when the same buffer can be imported directly.

> On the XVR-1200 "imported directly" cannot mean "sampled in place" — see *What
> the XVR-1200 can and cannot do with that path* above. The requirement is
> unchanged and is still met by an engine-side copy; it is the *implementation*
> that may not assume the sampler can read the client's target.

Desired hot-path properties:

```text
window move:
    no client repaint solely because the window moved
    no texture re-upload solely because the window moved

accelerated window frame:
    no CPU pixel copy
    no GPU readback
    no re-upload of the rendered frame

idle desktop:
    no continuous full-screen redraw

exclusive fullscreen, scanout-compatible buffer:
    no compositor draw pass when direct scanout is possible
```

Quake II/III and similar legacy OpenGL games are first-class performance benchmarks. Windowed rendering should remain on the accelerated buffer-import path rather than degrading to CPU copies or software composition.

---

# Software-rendered client path

`wl_shm` is a first-class path, not merely an emergency fallback.

For Qt Widgets and other raster clients:

```text
client raster backing store
        │
      wl_shm
        │
  buffer damage
        │
        ▼
B.QS texture cache
        │
partial glTexSubImage2D()
        │
        ▼
compositor texture
```

B.QS should upload only damaged regions whenever practical.

Occluded regions should not be drawn, and fully occluded surfaces should ideally produce no rendering work.

---

# Accelerated client path

For EGL/OpenGL clients:

```text
application
    │
 EGL/OpenGL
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
 EGLImage / native import
    │
 GL texture/resource
```

The compositor should avoid GPU → RAM → GPU round trips whenever direct buffer import is available.

On the XVR-1200 direct buffer import in the sampler sense is not available at all,
so this is the driver's obligation rather than the compositor's: the round trip has
to be removed inside Mesa and the kernel, by the engine-side copy, not by B.QS
choosing a different import. B.QS's side of it is unchanged - import the buffer,
sample the texture, do not read pixels back.

---

# Fullscreen and direct scanout

Fullscreen gaming is a first-class B.QS feature and must not be treated merely as a maximized window. B.QS distinguishes three presentation modes:

```text
windowed
    client buffer -> compositor -> desktop output

fullscreen at desktop mode
    client occupies the output at the current desktop video mode
    direct scanout is used when possible

exclusive fullscreen
    game requests a video mode/resolution
    -> B.QS selects and applies a matching DRM/KMS mode
    -> direct scanout is used when possible
    -> the previous desktop mode is restored on exit
```

## Exclusive fullscreen requirements

B.QS must provide a compositor-controlled mechanism for a game to request a real output mode change for exclusive fullscreen. This mechanism may require a B.QS-specific Wayland protocol and compatibility bridges for SDL/XWayland because normal desktop fullscreen semantics must not be assumed to imply a physical modeset.

The exclusive-fullscreen path must:

- enumerate output modes exposed by the DRM/KMS backend;
- allow selection of an exact or policy-approved game mode such as `640x480`, `800x600`, or another supported mode;
- perform a real DRM/KMS modeset when exclusive fullscreen is granted;
- update compositor/output state consistently with the active hardware mode;
- use direct scanout when the client buffer is scanout-compatible;
- avoid scaling the game to the desktop mode when a suitable requested hardware mode exists;
- restore the previous desktop mode, refresh rate, and output state when exclusive fullscreen ends;
- recover the desktop mode after client disconnect/crash whenever the backend remains alive;
- fall back safely to composited/scaled fullscreen when an exact hardware mode or direct scanout is unavailable.

Mode switching is an output/backend responsibility, not an OpenGL 1.3 renderer feature.

### Status — 2026-09-22

Implemented, hardware-tested separately from this list:

- output modes are enumerated from the connector and kept for the session;
- a real `drmModeSetCrtc` happens when exclusive fullscreen is granted, and the
  desktop mode is restored when it ends, when the client is removed, and when
  it crashes;
- compositor and `wl_output` state are republished at the new mode, so the
  window manager, the shell and the client all describe the same screen;
- a connector without the requested mode keeps the current one and the client is
  composited fullscreen, which is this list's own fallback.

**How a client asks, given that Wayland gives it no way to.**
`xdg_toplevel::set_fullscreen` carries no size and the protocol's model is that
the compositor hands out the output's own mode.  B.QS takes the size the client
had **before** it asked as the mode it is asking for: SDL creates the window at
the game's chosen resolution and only then requests fullscreen.  That is the
SDL compatibility bridge this section anticipates, and it needs no new protocol.
An XWayland client is not covered -- it learns state from `_NET_WM_STATE`, which
`XWaylandManager` does not set.

**Opt-in:** `BQS_FULLSCREEN_MODESET=1` now passes the same-process Quake III
640x480 → 1024x768 → desktop test. Physical and logical output updates are
published together, including `wp_viewporter` mode emulation.

**Not done:** zero-copy scanout. `BQS_DIRECT_PRESENT=1` with a supporting
Wildcat kernel and `present_copy=1` instead uses one engine copy into the hidden
display image, bypassing the textured composition pass for exact opaque
fullscreen buffers. Unsupported cases retain GL composition.

## Direct scanout

Direct scanout is likewise not part of the OpenGL 1.3 requirement. It is a DRM/KMS/output optimization.

When a surface is suitable for direct scanout, for example:

- fullscreen or exclusive fullscreen;
- opaque;
- output-sized for the active hardware mode;
- scanout-compatible buffer format/layout;
- no compositor element must be placed above it;

B.QS should bypass GL composition and present the client buffer directly when the backend supports it.

This is particularly important for SDL/OpenGL and GLX games.

### Status — 2026-09-22: one-copy presentation tested; zero-copy not done

Ordinary composition copies the client's render target into a compositor
texture, then draws a full-screen textured quad. Experimental direct presentation
now removes that second pass. This alone has not closed the gap to X; the older
claim that those two passes explained the entire gap was not established.

Measured, Quake III `demo four`, 1024x768, same settings both sides:

| | fps |
|---|---|
| X, screen pinned to the mode | 39.9 |
| B.QS, exclusive fullscreen, composited | 24.3 |
| B.QS, experimental one-copy path (2026-09-22, not a fresh X A/B) | 23.8 |

The corrected one-copy path is visually confirmed. It must invalidate GL damage
history without requesting another frame: doing both created a self-sustaining
copy/swap loop that copied unfinished client frames. A fresh-session CPU profile
shows copy completion waits and producer mutex contention; another, degraded
session exhausted texture memory retained by B.QS. Both need separate treatment
before attributing the remaining gap solely to GPU fill.

**Why the ordinary route is closed here.** A page flip to the client's own
buffer is not available: the client renders into the kernel's private 3D target,
and the dma-buf it exports is not a scanout-ready image -- the pixels only reach
it through the engine copy.  Two routes remain, both kernel-side:

1. one copy instead of copy-plus-quad, by having the engine write the display
   image directly (implemented experimentally);
2. no copy at all, by leasing the display target to the exclusive-fullscreen
   client so it renders where the CRTC already scans out.

(2) carries no new memory-safety surface as long as the KERNEL keeps building
the target descriptor, as it does for the X server today: the client supplies no
base, so it can write exactly the image it already owns and nothing else.

---

# Damage-driven rendering

B.QS should be event- and damage-driven rather than continuously redrawing the entire desktop.

Desired behavior:

```text
no damage
    → no redraw
    → no swap/present work unless required by the backend

small damage
    → redraw only required visible regions

client buffer damage
    → upload only affected texture regions when possible
```

This policy is important on memory-bandwidth-limited hardware.

---

# Development portability

B.QS should be developable on a modern workstation while preserving the target rendering constraints.

The compositor core and GL 1.3 renderer should be usable with a nested development backend such as:

```text
B.QS
 │
 ├── host Wayland/X11 window
 │
 └── OpenGL/EGL context
```

Client applications still connect to B.QS as a real Wayland server; only the final B.QS output is nested inside the host desktop.

A headless backend may also be provided for automated tests.

Development on a newer GPU must not silently introduce newer rendering requirements. Debug builds should validate the approved GL feature set, and Mesa version overrides or equivalent test configurations may be used as an additional guard.

---

# Performance principle

B.QS optimizes for **latency, memory bandwidth and unnecessary work** before visual effects.

The preferred order is:

1. avoid work entirely;
2. redraw only damaged visible regions;
3. avoid CPU/GPU copies;
4. avoid unnecessary synchronization;
5. use real exclusive modesetting for games that request it;
6. use direct scanout where appropriate;
7. only then consider hardware-specific compositor paths.

The target is a desktop that feels immediate on the XVR-1200 while retaining a renderer architecture that can be developed and tested on other Mesa-capable systems.
