# Input latency: the main thread holds libinput up

2026-10-01 status: a prepared-menu reuse experiment is running on the Blade and
looks correct, but the live session still produced 23 full menu renders,
24 full menu updates, 93 main-thread stalls over 16 ms (maximum 114 ms), and
eight libinput warnings. The session was not a controlled-rate comparison.
See `findings/phase7_dri/bqs_interactive_2026-10-01.md` in the parent tree.
The menu latency criterion remains open; further menu tuning is paused while
large-window resize has priority.

Reported 2026-09-28 by Bogdan against `bqs 0.2.3-1` on the Blade.  He opened the
B.QS menu and nothing else, and the log said:

```
libinput error: event1  -  USB OPTICAL MOUSE: client bug: event processing lagging behind by 29ms, your system is too slow
libinput error: event1  -  USB OPTICAL MOUSE: client bug: event processing lagging behind by 22ms, your system is too slow
libinput error: event1  -  USB OPTICAL MOUSE: client bug: event processing lagging behind by 49ms, your system is too slow
libinput error: event1  -  USB OPTICAL MOUSE: client bug: event processing lagging behind by 40ms, your system is too slow
libinput error: event1  -  USB OPTICAL MOUSE: client bug: event processing lagging behind by 48ms, your system is too slow
libinput error: event1  -  USB OPTICAL MOUSE: WARNING: log rate limit exceeded (5 msgs per 60min). Discarding future messages.
libinput error: client bug: timer button-debounce-debounce-event1: scheduled expiry is in the past (-47ms), your system is too slow
libinput error: client bug: timer button-debounce-debounce-short-event1: scheduled expiry is in the past (-60ms), your system is too slow
```

Not acceptable for a desktop: 50 ms is three frames of a pointer that does not
move.

## What it is not

The sparc64 vDSO's `CLOCK_MONOTONIC` ran backwards across CPUs (by 10-30 ms,
`findings/phase6_kernel/vdso_monotonic_backwards_2026-09-28.md` in the parent
repository), which could have faked exactly these numbers.  The Blade now boots
with `vdso=0`, the clock was measured monotonic under it, and the warnings are
still there.  So they are real.

## What the two messages measure

- **"lagging behind by N ms"**: libinput compares the kernel's timestamp on an
  evdev event with the time it gets to process it.  N ms is how long the event
  sat in the kernel before B.QS read it.
- **"scheduled expiry is in the past (-N ms)"**: a libinput timer (the button
  debounce) fired N ms late.  libinput's timers are a timerfd that the
  compositor has to dispatch, so the fd went unserviced for that long.

Both say the same thing: for 20-60 ms at a time, the thread that owns the
libinput fd did not return to its event loop.

## Why the menu does it

`LibinputSeat` (`platform/input/LibinputSeat.*`) is a `QObject` on the main
thread, woken by the Qt event loop.  The main thread also:
- builds and lays out the shell's Qt Widgets (menus, deskbar), and renders
  them off-screen (`ShellWidget`);
- uploads the result as a texture;
- composites every output.

So opening a menu, which builds widgets and renders them the first time,
stalls input for exactly as long as that takes.  This is inferred from the
architecture and the timing, not yet measured.

## Plan

1. **Measure where the stall is.**
   - `perf record -g` on `bqs` while the menu is opened a few times, with the
     dbgsym packages installed (qterminal's resize was profiled the same way
     on 2026-09-27).
   - Separately, instrument the main thread: log any event-loop iteration
     longer than 8 ms, with what it ran.  That gives a stall histogram
     independent of perf's sampling.
2. **Fix the cause the profile names.**  Likely candidates: menu widgets
   created on first open (pre-create them), a full shell re-render or upload
   where a partial one would do, and synchronous work in the open animation.
3. **Take input off the main thread regardless.**  Read libinput in its own
   thread and queue the events to the main thread.  libinput then always
   dispatches promptly and its debounce timers run on time.  Keyboard and
   focus logic stays on the main thread.  (This used to say the pointer is
   drawn into the scene with the cursor plane unused, from a DRM state reading
   of `crtc=(null)`, `fb=0` on 2026-09-28.  Wrong: `KmsBackend::updateCursor`
   has driven the plane since 6a2eec1, and with B.QS up on 2026-09-29 the state
   read `crtc=crtc-0 fb=39 crtc-pos=32x32+957+537`.  The plane is off only
   while a client hides the pointer, which is likely what that reading caught.
   Pointer motion requests no frame (`Compositor::handleMouseMove` renders
   only for a toplevel drag); that part is read from the code, not measured,
   because the Blade kernel has no `CONFIG_INPUT_UINPUT` to drive a pointer.)

## First measurement — 2026-09-28

`BQS_STALL_MS=<n>` (in `main.cpp`) reports every time the main thread was busy for more than n ms:
a 10 ms precise timer measures how late it fires, which is the delay the libinput fd sees too.
`QAbstractEventDispatcher::awake()`/`aboutToBlock()` cannot measure it on the GLib dispatcher: both
bracket `g_main_context_iteration()`, which waits and dispatches in one call.  A first attempt that
used them reported nothing even at a 1 ms threshold.

On the Blade: a test instance (`--kms`, 1920x1080, dev build) and `tests/manual/popupreuse.c`
doing 5 popup show/dismiss cycles over a 200x200 window, then idle:

| threshold | stalls | the longest |
|---|---:|---|
| 1 ms | 57 | 29 ms |
| 16 ms | 7 | 18, 24, 27, 28, 28, 29, 32 ms |

So the stalls are there before any menu is involved: compositing one small client and its popup
already holds input for up to 32 ms.

**What the stalls are made of** (the same run, 10 cycles, `perf record -F 499 -g` on the test
instance: 12 stalls over 16 ms, 17-33 ms).  All of it is in the render path, and all of it is in
our own stack:

| share | where |
|---:|---|
| ~10% | Mesa's texture sync at draw time: `drawImage → drawTexturedQuad → wildcat_hwtl_draw → wildcat_vbuf_sync_texture_unit → __memcpy_large`, a changed image copied again inside the frame |
| ~5% | the kernel's SWAP ioctl busy-waiting: `udelay` under `wc_3d_swap`.  The main thread, and libinput with it, waits in the kernel |
| 6.9% | B.QS's own `Gl13Renderer::uploadImage` |
| ~5% | softpipe's `softpipe_is_resource_referenced` / `softpipe_flush_resource` under the texture map in the same sync |

`__memcpy_large` is 22.6% of the samples in all, the rest of it under `drawImage`'s upload.

**Why the SWAP waits at all.**  `KmsBackend::scheduleFrame()` rendered on any damage in the next
event-loop pass, and every cursor move is damage.  So B.QS swapped again while its previous frame
was still held by the kernel for the vertical blank, and the kernel made it wait in the ioctl:
`wc_swap_wait_release()` sleeps up to 30 ms for the VRT interrupt's release, then busy-polls for the
next blanking interval (the `udelay` in the profile).  The kernel counter showed producers sleeping
about 10 ms on average (`hold_waiters`).

**Fixed by pacing (2026-09-28).**  After each presented frame, `KmsBackend` asks for one DRM vblank
event (`drmWaitVBlank`, `DRM_VBLANK_EVENT`, read through a `QSocketNotifier`), and damage in the
meantime only marks a frame wanted.  The kernel releases a held swap in the VRT interrupt before it
sends the vblank event, so the next frame's swap finds the previous one released.  A 50 ms
watchdog covers a missing event; `BQS_VBLANK_PACING=0` restores the old behaviour.

A/B on one build, interleaved (the popup client, 10 cycles, `BQS_STALL_MS=16`):

| pacing | stalls over 16 ms |
|---|---|
| off | 10 (18-29 ms) |
| on | 1 (31) |
| off | 11 (17-36 ms) |
| on | 4 (45, 33, 18, 18) |

The 45 ms one is startup (Xwayland's window manager connecting).  The rest are the other causes
above.

**Next:**
- keep the texture sync's copy out of the draw, or at least to the rows that changed;
- the kernel's forced-release spin (`udelay(1)` up to 40 ms in `wc_swap_wait_release`) only runs
  when a release is late, which pacing makes rare; leave it until a stall shows it again;
- then Bogdan's menu with `BQS_STALL_MS=16`.

## Second round — 2026-09-29

The re-measurement ran B.QS on the development Mesa (`mesa-run.sh`, which works for B.QS: the dev
tree is glvnd-enabled).  With pacing in, a ten-popup run has about two stalls over 16 ms, 17-33 ms.
Two things were found and fixed on the way.

**B.QS never ran its teardown.**  With no signal handling, SIGTERM killed it where it stood, so no
exit report ever printed.  It now quits the event loop on SIGTERM/SIGINT/SIGHUP (3d8201d).  Running
the teardown for the first time found a use-after-free: libinput closed its devices through a seat
session `~QObject` had already deleted, a segfault on every clean exit.  `~KmsBackend` now deletes
input first and the session last.

**Mesa's texture re-upload copied what it did not need to.**  A changed image went: B.QS converts it
→ `glTexSubImage2D` copies it into the softpipe resource → at draw time the driver copied the written
rows AGAIN into a staging buffer (16% of all samples) → the kernel copied them into the ring.  And
the rows were full texture width (2048 for a shell layer), so a small damage rectangle re-sent
kilobytes per row.  With ABI 1.70 (`TEX_UPLOAD` of a rectangle from strided rows, proven by
`tests/wc3dtexsub.c rect` in drm-wildcat) the driver sends only the written rectangle, straight out
of the resource:

| | full-width bands (`WILDCAT_TEX_RECT=0`) | rectangles |
|---|---|---|
| bytes, 135 updates | 67.6 / 67.6 MiB | 39.6 / 40.2 MiB, all direct |
| stalls over 16 ms | 4 / 2 | 1 / 0 |
| staging memcpy in the profile | 16% | 0.6% |

Accepted 2026-09-29 as `rect2-20260929` (gate 43 arms, Piglit 2089/0/0/161, 0 changes; no B.QS
segfault on any gate exit).

**What is left in a stall frame** (perf, rectangle build): `util_copy_box` under `glTexSubImage2D`
(9.4%, the copy into the softpipe resource), `qt_memfill` (7.1%, clearing images), B.QS's own
conversion in `uploadImage` (4.8%), and the kernel's `copy_from_user` into the ring (7.1%, the one
copy that has to happen).  The first three are B.QS's.  Next: why so much is repainted and filled per
frame (40 MiB for ten popup cycles is still ~300 KiB per update), then Bogdan's menu test with
`BQS_STALL_MS=16`.

## Third round — 2026-09-29: the shell repainted and re-uploaded whole

Where the ~300 KiB per update went, from a trace of every `uploadImage` in the ten-popup run:

| texture | uploads | each | total |
|---|---|---|---|
| Deskbar layer, 136x1080 | 49 | 574 KiB, whole | 27.5 MiB |
| the test client, 200x200 | 88 | 156 KiB | 13.4 MiB |
| the popup, 100x60 | 10 | 23 KiB | 0.2 MiB |

The client's share is its own: 88 commits, each damaging its whole surface.  The Deskbar's was B.QS's:
any `update()` in it (the system monitor, the clock) made `ShellWidget::backingImage()` fill the
whole 136x1080 image, re-render every widget, upload all of it, and damage the whole strip of the
output.

`ShellWidget` now takes its damage from Qt itself.  While Qt handles the layer's UpdateRequest it
repaints its own backing store, and every widget it repaints gets a paint event carrying the region;
an application event filter collects those (a per-widget filter misses a scroll area's viewport,
whose paint events `QAbstractScrollArea`'s own filter consumes).  Only that region is filled,
re-rendered, uploaded and reported as output damage.  Qt changes its backing store without a paint
event in exactly two places, the blits for moved and scrolled opaque widgets, so B.QS sets
`QT_NO_FAST_MOVE`/`QT_NO_FAST_SCROLL` for itself (not for clients).  `tst_shellservices
shellLayerDamage` compares each incremental image with a whole render through text, move, scroll
area, list view, hide, show, delete, add and resize; without the two switches it fails at the move,
as predicted.  `BQS_VERIFY_SHELL_DAMAGE=1` makes B.QS do that comparison on every incremental render
and warn: zero misses on the Blade (ten-popup run) and nested (menu, search, hover, audio manager,
tabs, tooltip, a client's Deskbar row, the clock ticking).

Interleaved on the Blade, same run, before / after:

| | before | after |
|---|---|---|
| bytes uploaded, 135 updates | 40.2 / 40.2 MiB | 15.6 / 15.6 MiB |
| stalls over 16 ms | 1 / 1 (28, 27 ms) | 1 / 0 (28 ms) |
| B.QS samples (perf, same run) | 531 | 410 |
| of them `backingImage` | 67 | 11 |
| of them `drawImage` (the upload) | 41 | 2 |
| of them `qt_memfill` | 34 | 1 |

What remains is the client's own traffic: `syncSurface` converting XRGB8888 (kept deliberately, see
`uploadImage`) and Mesa's copy into the softpipe resource.

The first gate (`shell1`) failed the blink detector: 15 A-X-A singletons under CPU load, against none
in any earlier gate, reproduced 2/2 (old binary 0/0).  Grabbing both scanout images showed the
Deskbar strip's row 44 at 165 in one and 164 in the other.  The image was exact
(`BQS_VERIFY_SHELL_DAMAGE=1`) and whole-texture uploads (`WILDCAT_TEX_ROWS=0`) still flickered, so
it was the compositing: a 1:1 image sampled GL_LINEAR gives a sharp edge a value one level apart
under different scissors, and a partial repaint left the two buffers different.  Shell images are
now sampled NEAREST at a whole device pixel ratio (d2f2b3e): 0/0 singletons.

Accepted 2026-09-29 as `shell2-20260929` (gate 43 arms, blink detector 0 singletons in every phase;
Piglit 2089/0/0/161, 0 changes against `rect2`).

## Interactive menu check — 2026-10-01

Bogdan opened and closed the Be menu several times and moved the mouse over the Deskbar under
`BQS_STALL_MS=16`. The B.QS log recorded repeated stalls over 16 ms and libinput event/timer lag;
the menu test therefore does not meet the acceptance below. `perf record -g -F 99` captured 836
samples without loss. The largest flat self-time symbols were `__memcpy_large` (4.03%), `memset`
(3.35%), Qt raster fill (3.16% and 2.13%), kernel `wc_ring_drain` (2.72%) and `udelay` (2.00%).
These are shares of the full recording, including work outside individual menu opens; they do not
attribute a single stall to a call chain. The Wildcat project's
`interactive_20261001` capture contains the raw logs, profiles and timing markers.
The [resize notes](RESIZE.md) summarize the resize profiles from the same capture.

The symbolized stacks show where the menu's CPU goes. Inclusive, weighted by sample period,
`ShellWidget::backingImage` is 30.14%, `renderRegion` is 28.98%, and `AppItemDelegate::paint` is
18.14%. On an app-row hover, `LauncherView::handleMouseMove()` called `setCurrentIndex()` and then
`needsUpdate()`, which made `MenuView::invalidate()` repaint the entire 620×520 menu. The extra
`update()` and `needsUpdate()` are removed. `tst_shellservices launcherHoverDamage` checks that
the selection image is correct and its damage stays smaller than the whole menu. Direct delivery
to the list viewport, the usual physical path, never emits `needsUpdate`; the code change has
limited effect there.

The 2026-10-01 Blade recheck without `perf` still logged stalls over 16 ms, though Bogdan found
the menu a bit more responsive. The profiled run was perturbed by slow PMU interrupts, which
printed through the serial console, so its stall counts are unsuitable for acceptance. A timed
physical sweep without `perf` then found 127 stalls in 67 seconds. The 123 slow frames all spent
over 16 ms rendering and none spent over 16 ms swapping. Qt's full menu update had a median 22 ms,
and 86 full menu renders had a median 31 ms; row-sized renders were around 4 ms. B.QS now prepares
the launcher while offscreen, keeps the offscreen widget shown across opens, and resets the current
row without a blanket invalidation. Blade verification is next.

The same session's qterminal resize and a second session's xterm resize also generated many stalls
and libinput warnings. Their profiles are summarized in `todo/RESIZE.md`. The next latency step is
to correlate a stall with its call chain or trace the event-loop phases around menu activation,
then remove the expensive synchronous work from that phase.

## Acceptance

- No libinput lag or timer warning while opening and closing the menu, or
  moving the mouse fast over the desktop and over clients.
- No stall over 16 ms while doing that, by `BQS_STALL_MS=16`.
