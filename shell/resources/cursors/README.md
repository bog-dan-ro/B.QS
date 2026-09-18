# Cursors

Haiku's own pointer artwork, rendered to the size the Wildcat cursor plane
takes (32x32).

| File | Haiku icon | Qt shape | Hotspot |
| --- | --- | --- | --- |
| `Pointer.png` | `Pointer` | `Qt::ArrowCursor` | 1,1 |
| `ResizeEastWest.png` | `ResizeEastWest` | `Qt::SizeHorCursor` | 8,7 |
| `ResizeNorthSouth.png` | `ResizeNorthSouth` | `Qt::SizeVerCursor` | 8,9 |
| `ResizeNorthWestSouthEast.png` | `ResizeNorthWestSouthEast` | `Qt::SizeFDiagCursor` | 8,8 |
| `ResizeNorthEastSouthWest.png` | `ResizeNorthEastSouthWest` | `Qt::SizeBDiagCursor` | 7,8 |

## Where they come from

The sources are the SVG exports of Haiku's HVIF cursors, MIT licensed,
Copyright (c) 2007-2025 Haiku, Inc.:

- artwork: <https://github.com/darealshinji/haiku-icons> (`svg/cursors`),
  exported from <https://cgit.haiku-os.org/haiku/tree/data/artwork>
- hotspots and the shape names: <https://codeberg.org/aperezdc/xcursor-haiku>
  (`icons.lst`), which states them against a 48-pixel reference and floors the
  division, so 32-pixel hotspot = 32 * spot / 48

To regenerate, render each SVG onto a transparent 32x32 canvas - the art then
fills about 19 pixels of it, which is the theme's own 32-pixel output size:

```sh
rsvg-convert -w 32 -h 32 -f png -o Pointer.png haiku-icons/svg/cursors/Pointer.svg
```

## Why they are black and white

They are not converted to black and white here: Haiku's cursors already are a
white body with a black outline, which is exactly what the hardware sprite can
show. It has three colours - transparent, foreground and background - and the
driver picks between the two opaque ones by luma (`wc_cursor_build()` in
`drm-wildcat/wildcat_cursor.c`), so a cursor with real colour in it would reach
the screen as a silhouette.
