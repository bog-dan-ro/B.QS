# Interactive resize is slow for every Qt client

Reported by Bogdan on 2026-09-28 for qterminal ("We need to profile again the resize as it's still
quite slow"), and on 2026-09-29 for other Qt applications too: "not only qterminal is slow when
resizing, also other qt apps".  A 2026-09-27 profile of the qterminal resize exists (see
`todo/INPUT_LATENCY.md`); it predates the frame pacing and the ABI 1.67/1.70 upload work.

## Interactive profiles — 2026-10-01

Bogdan dragged qterminal's edge under B.QS while `perf record -g -F 99` sampled both processes.
He then dragged an xterm edge under a fresh B.QS session, and reported that Qt felt slower. xterm
uses XWayland, so this is a different protocol path and the gestures were not controlled; the
sample percentages describe each run, not a speed ratio. The `perf.data`, reports, B.QS logs and
timing markers are in `../../findings/phase7_dri/interactive_20261001/`.

| resize run | client share of sampled cycles | B.QS share | largest self-time symbols |
|---|---:|---:|---|
| qterminal | 55.69% | 43.44% | B.QS `uploadImage` 16.62%; qterminal `qt_rectfill_argb32` 9.13%; B.QS `__memcpy_large` 11.68% |
| xterm | 6.18% | 93.82% | B.QS `uploadImage` 39.05%; B.QS `__memcpy_large` 17.82%; kernel `U3copy_from_user` 8.14% |

Both workloads therefore spend substantial CPU in B.QS uploading client buffers. qterminal
additionally spends substantial CPU painting and managing its own buffer. The qterminal drag had
hundreds of B.QS main-thread stalls over the 16 ms threshold and libinput timing warnings, so the
desktop responsiveness requirement still fails. A GTK `zenity` attempt could not run on this Blade
("Target has no JIT support"); `weston-simple-shm` had no border to drag, so neither supplies a
usable baseline.

The code also suggested a needless part of each size change: `uploadImage` calls `glTexImage2D`
whenever content dimensions change, even when the texture already has the same power-of-two backing
dimensions. A trial kept the allocation and uploaded the whole new buffer. It made the large case
consistently slower on the Blade, so it was reverted.

`tests/manual/resizeprobe.cpp` makes 240 client-initiated size changes, 50 ms apart. Its large mode
varies between 1600–1796 by 750–897 pixels; every size fits one 2048×1024 texture allocation.
The client paints the entire widget. Repeated runs on the Blade:

| large run | client elapsed | B.QS cycles | B.QS stalls over 16 ms |
|---|---:|---:|---:|
| packaged B.QS | 17.38 s, 17.27 s | 17.05 billion in measured run | 195 |
| retained-allocation trial | 18.52 s, 18.38 s | 18.36, 18.24 billion | 190, 198 |

The requested 240 × 50 ms is 12 seconds, so this automated large resize falls behind even without
mouse interaction. A joint `perf` profile of the packaged B.QS and this probe gives 54.64% of
samples to the client and 45.17% to B.QS. Qt's `qt_rectfill_argb32` alone is 29.21% of total;
B.QS's `uploadImage` is 16.42%, its `__memcpy_large` is 12.58%, and kernel `U3copy_from_user`
is 3.81%. Both CPUs being near saturation is consistent with Bogdan's observation. The small
mode (640–836 by 420–567) completed in about 12.1 seconds, matching his report that smaller
windows are acceptable.

B.QS now limits configure requests to one per 100 ms while the user drags a window larger than one
million pixels. The frame still follows the pointer immediately, and releasing the button sends
the final size. The synthetic probe is client-initiated, so it cannot validate this interactive
limit. Bogdan then dragged a large qterminal window with the limit running. The profile lasted
58.14 s, versus 36.93 s for the earlier drag. From each B.QS log interval:

| qterminal drag | stalls over 16 ms per profile second | median stall | 90th percentile | longest |
|---|---:|---:|---:|---:|
| earlier B.QS | 10.7 | 82 ms | 114 ms | 251 ms |
| configure limit | 11.1 | 64 ms | 100 ms | 152 ms |

This suggests shorter stalls, but the drags were not controlled and both still produced libinput
warnings. The changed profile again splits CPU nearly evenly between qterminal (53.46% plus pooled
threads) and B.QS (42.91%). B.QS `uploadImage` remains 13.63% of total self time and its
`__memcpy_large` 9.63%. Bogdan later reported that this large drag felt a bit smoother, so the
100 ms limit stays. The warnings and long stalls still leave the resize item open.

During a later qterminal drag, releasing the left button over an empty part of
the Deskbar left the resize grab active. The Deskbar owns its full rectangle,
including empty space; `Compositor::handleMouseRelease()` asked the shell to
handle release before the window manager, so the window manager never saw it.
An active decoration interaction now receives release first. Bogdan repeated
the case on the Blade and confirmed that resizing stops on release. The edge
then lies under the Deskbar and cannot be grabbed again there, which he accepts.

## Next checks

1. Profile the pixel swizzle and Mesa copy separately before changing buffer
   formats or the upload path. The alternate GL_BGRA upload was previously measured slower on this
   hardware (`Gl13Renderer::uploadImage` comment).
