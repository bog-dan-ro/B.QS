# Input latency: the main thread holds libinput up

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
   focus logic stays on the main thread.  The pointer still waits for a
   composited frame: B.QS draws it into the scene, and the cursor plane is
   unused (`crtc=(null)`, `fb=0` in the DRM state on 2026-09-28).  Moving it
   to the cursor plane would decouple it too; that is a separate step.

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

**Next:**
- make the SWAP wait sleep instead of spin (K6 did the same for the ring drain);
- keep the texture sync's copy out of the draw, or at least to the rows that changed;
- then Bogdan's menu with `BQS_STALL_MS=16`.

## Acceptance

- No libinput lag or timer warning while opening and closing the menu, or
  moving the mouse fast over the desktop and over clients.
- No stall over 16 ms while doing that, by `BQS_STALL_MS=16`.
