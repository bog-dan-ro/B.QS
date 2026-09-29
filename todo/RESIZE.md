# Interactive resize is slow for every Qt client

Reported by Bogdan on 2026-09-28 for qterminal ("We need to profile again the resize as it's still
quite slow"), and on 2026-09-29 for other Qt applications too: "not only qterminal is slow when
resizing, also other qt apps".  A 2026-09-27 profile of the qterminal resize exists (see
`todo/INPUT_LATENCY.md`); it predates the frame pacing and the ABI 1.67/1.70 upload work.

## Not yet known

Whether the time is Qt's, the client's, or ours.  Nothing below is measured.  These are only the
places to look, in the order a resize step passes through them:
- the client renders the new size and attaches a new `wl_shm` (or dmabuf) buffer;
- B.QS gets a buffer of a new size, so `Gl13Renderer::uploadImage` reallocates the power-of-two
  texture, and the new size is a whole-map upload, never a row band or rectangle;
- Mesa allocates the new texture (TEX_ALLOC) and frees the old one;
- the kernel stages the upload into the ring.

## Plan

1. Profile the compositor AND one client together on the Blade while Bogdan drags a window edge:
   `perf record -g` on both pids, with the dbgsym packages or the dev builds; the drag needs a
   person on the mouse.
2. Compare with a non-Qt client (a GTK or plain SDL window), to see whether the cost follows Qt.
3. Only then change something.
