# Cursors

Haiku's hand is the default cursor in B.QS. The hand and resize images fit the
Wildcat cursor plane (32x32).

| File | Haiku icon | Qt shape | Hotspot | Drawing |
| --- | --- | --- | --- | --- |
| `Pointer.png` | `Pointer` | `Qt::ArrowCursor` | 2,2 | 28x24 |
| `ResizeEastWest.png` | `ResizeEastWest` | `Qt::SizeHorCursor` | 14,12 | 31x20 |
| `ResizeNorthSouth.png` | `ResizeNorthSouth` | `Qt::SizeVerCursor` | 13,15 | 20x31 |
| `ResizeNorthWestSouthEast.png` | `ResizeNorthWestSouthEast` | `Qt::SizeFDiagCursor` | 13,13 | 23x23 |
| `ResizeNorthEastSouthWest.png` | `ResizeNorthEastSouthWest` | `Qt::SizeBDiagCursor` | 12,13 | 23x23 |

## Where they come from

The sources are the SVG exports of Haiku's HVIF cursors, MIT licensed,
Copyright (c) 2007-2025 Haiku, Inc.:

- artwork: <https://github.com/darealshinji/haiku-icons> (`svg/cursors`),
  exported from <https://cgit.haiku-os.org/haiku/tree/data/artwork>
- hotspots and the shape names: <https://codeberg.org/aperezdc/xcursor-haiku>
  (`icons.lst`), which states them against a 48-pixel reference and floors the
  division

## Rendering them at the size of the sprite

Each drawing sits in the top left of its canvas and fills a little over half of
it - the widest of them, `ResizeEastWest`, spans 152 of 256 units - so rendering
the canvas at 32 would waste three quarters of the cursor plane on nothing. The
canvas is rendered at **53** instead and the top left 32x32 of it kept: 53 is
the largest whole size at which no drawing in the set reaches past 32
(32 * 256 / 152 = 53.9), so every one of them is as large as the plane allows
and none is clipped. Hotspots scale by the same 53/48, floored, which keeps each
one where the theme puts it within the drawing.

```sh
rsvg-convert -w 53 -h 53 -f png -o /tmp/Pointer-53.png haiku-icons/svg/cursors/Pointer.svg
magick /tmp/Pointer-53.png -crop 32x32+0+0 +repage Pointer.png
```

Adding a cursor whose drawing extends further than these do means re-deriving
that 53 from the new widest one and re-rendering the whole set, so that the
cursors stay in proportion to each other.

## Why they are black and white

They are not converted to black and white here: Haiku's cursors already are a
white body with a black outline, which is exactly what the hardware sprite can
show. It has three colours - transparent, foreground and background - and the
driver picks between the two opaque ones by luma (`wc_cursor_build()` in
`drm-wildcat/wildcat_cursor.c`), so a cursor with real colour in it would reach
the screen as a silhouette.
