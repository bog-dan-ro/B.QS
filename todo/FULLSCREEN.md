# Fullscreen clients: scaling and framing

Found on the Blade on 2026-09-28, while Bogdan was changing Quake III /
Team Arena resolutions under B.QS at 1920x1080 (composited, no scanout lease).
Evidence: `findings/phase7_dri/manual_team_arena_session_2026-09-28.md` in the
parent repository.

## 1. Non-16:9 modes are stretched

At 1280x1024 the game filled the 1920x1080 output with no bars: 5:4 stretched
to 16:9, everything about 42% too wide.  xdg-shell's `set_fullscreen` says a
surface smaller than the output is centred, with the rest filled.  B.QS should
scale it keeping its aspect ratio, and put the bars around it.

## 2. After one mode change the frame sat in a corner

At 856x480 the live frame filled only the bottom-left 0.625 of the screen
(1201 pixels wide, measured from two scanout grabs), and stale pixels from
earlier modes filled the rest.  The arithmetic fits the buffer being scaled as
if it were 1368x768, but that size never appears in the game's mode log, so
where the size goes wrong is unknown.  Candidates: B.QS's surface-size
tracking, SDL's mode emulation, or the EGL window size.  Next time, run the
client with `WAYLAND_DEBUG=1` across the mode change and compare the attached
buffer sizes with what B.QS draws.

## 3. Going fullscreen shows a small window first

For about a second, the client appears as a small borderless window at the top
left, with the deskbar still visible, before it fills the screen.  Possibly
the same size bookkeeping as item 2.
