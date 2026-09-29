# Fullscreen clients: scaling and framing

Found on the Blade on 2026-09-28, while Bogdan was changing Quake III /
Team Arena resolutions under B.QS at 1920x1080 (composited, no scanout lease).
Evidence: `findings/phase7_dri/manual_team_arena_session_2026-09-28.md` in the
parent repository.  All three were reproduced and fixed on 2026-09-29, nested
(Xephyr :7 at 1920x1080, host SDL 3.4.16 through sdl2-compat 2.32.72, which
is the same stack the Blade's games use).

## 1. Non-16:9 modes are stretched — SDL's default, and B.QS did not centre

SDL emulates a fullscreen video mode on Wayland by giving the surface a
`wp_viewport` destination, and without the `SDL_VIDEO_WAYLAND_MODE_SCALING`
hint it asks for the whole output (`GetModeScaleMethod()` in
`SDL_waylandwindow.c` returns STRETCH).  B.QS drew exactly what the client
asked for.

With `aspect`, SDL asks for the mode's own shape (1350x1080 for 1280x1024), and
xdg_toplevel.set_fullscreen then says the compositor centres a surface that does
not cover the output and fills the rest.  B.QS drew it at the top left instead.

Fixed: `Session` gives clients `SDL_VIDEO_WAYLAND_MODE_SCALING=aspect` unless
the user set it; `Window::presentationRect()` centres a fullscreen surface
smaller than the output, the view (input, popups) follows it, and the
compositor fills the rest black.  Quake III at 1280x1024: the frame spans
x 286-1634 of 1920, black either side.

## 2. After one mode change the frame sat in a corner — the game, not B.QS

SDL's emulated mode list has 1368x768, and `SDL_GetClosestFullscreenDisplayMode`
prefers the closest aspect ratio: 1368/768 = 1.78125 is nearer 856/480 = 1.7833
than 864x486's exact 16:9.  So ioquake3's `SDL_SetWindowDisplayMode(856x480)`
got 1368x768, the drawable became 1368x768, and ioquake3 kept rendering
`glConfig.vidWidth` x `vidHeight` = 856x480 into its bottom left (GL's origin),
leaving the rest of the buffer undrawn — the "stale pixels from earlier modes".
The `sdlmode` probe measured the frame at (0,406)-(1200,1078), Bogdan's 1201x675.

Fixed in ioquake3, not here: `sparc64-fullscreen-actual-mode.patch` (Debian
`debian/patches`, Gentoo `files/`, ebuild `-r2`) reads the mode back after
`SDL_SetWindowDisplayMode` and renders at it ("Display mode 856x480 is not
available, using 1368x768"); the frame then fills the screen.  Any SDL client
that assumes it got the mode it asked for has the same bug.

## 3. Going fullscreen showed a small window first — B.QS's exclusive test

A fullscreen window got the output to itself only when its presented surface
covered the output, so the frames before the client caught up (and every
smaller mode) took the ordinary path: the surface at the top left, with the
desktop and the Deskbar around it.  Now a fullscreen, opaque window always gets
the output, centred on black.  A 50 ms screenshot burst of Quake III starting at
1024x768: desktop and Deskbar until the game maps, then its first frame centred
unscaled on black (x 448-1464), then the aspect-scaled frame (x 240-1672);
the Deskbar never shows over it.

## 4. A scaled fullscreen game was never fully repainted — B.QS trusted QtWayland's damage

Found on the Blade while checking the above, with Bogdan watching the monitor: Quake III at
1280x1024, scaled by SDL's viewport (stretch or aspect), showed bands of stale frames with
vertical streaks and a green strip at the right, on the installed 0.2.3 as much as on the new
build (so not caused by the centring).  `BQS_FULL_REPAINT=1` made it correct.

QtWayland's commit treats buffer damage at buffer scale 1 as already in surface coordinates
(`QWaylandSurfacePrivate`, QTBUG-85461), which it is not once wp_viewport scales: a 1280x1024
buffer shown at 1350x1080 reported damage covering 1280x1024 of it, and with a buffer age of 3
the rest mixed older frames.  `Window::takeDamage` now damages the whole window when
`SurfaceView::isViewportScaled()`.  Bogdan: "slow but looks okay" (the slowness is the CPU path every
client wider than 1024 takes since the engine-copy stopgap, `docs/11-textures.md` section 11.14.6).

Seen once on the way and still open: the game's own DRAW rejected by the kernel at 1280x1024
(`entry 59/60 type 6 ... hdr 0x400006 (-22); target valid 1 1280x1024 extent 0x3ff0000`).


Accepted 2026-09-29 with B.QS 375979c and module d80619e: gate `fs2-20260929` (43 arms; the first
run, `fs1`, failed only on the known `wcswapmisr` flake) and Piglit `fs1-20260929` (2089/0/0/161,
0 changes against `shell2`).
