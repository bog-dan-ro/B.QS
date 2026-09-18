# Visual reference

B.QS reproduces a look that already exists, so its colours and metrics are
**measured, not invented**. This directory holds the screenshots the values in
`decorations/BeLook.cpp` were sampled from.

The screenshots belong to the Haiku project and are not tracked in this
repository. Fetch them with:

```sh
cd reference/haiku
for n in deskbar apps-1 apps-2 apps-3 apps-4 stack tile drilldown icons \
         prefs-1 replicants workspaces; do
    curl -sLO "https://www.haiku-os.org/files/slideshow/$n.png"
done
```

They come from the Haiku slideshows at
<https://www.haiku-os.org/slideshows/haiku-1/> … `haiku-4`.

## Measured values

Every number below was read out of the pixels of the named file, so a change to
`BeLook` should come with a new measurement rather than an opinion.

| Element | Value | Where it was read |
| --- | --- | --- |
| Desktop backdrop | `51,102,152` | any file, outside every window |
| Panel / menu / window background | `216,216,216` | `deskbar.png` window interiors |
| Frame rings, outside in | `163,163,163` · `246,246,246` · `232,232,232` · `214,214,214` | `deskbar.png` left border at `y=600`, `x=41..45` |
| Frame line against the client | `163,163,163` | same, `x=45`; and top border `y=439` |
| Frame outer edge, bottom and right | `137,137,137` | `deskbar.png` bottom border `y=786`, right border `x=520` |
| Active window tab | gradient `255,234,156` → `255,203,0` | `apps-1.png` Terminal tab, `x=120`, `y=417..440` |
| Inactive window tab | gradient `246,246,246` → `232,232,232` | `apps-1.png` `x=320`, `y=1..24` |
| Tab gradient | top = `tint(fill, 0.39)` | both tabs above give the same factor |
| Tab outline | `157..163` grey | `apps-1.png` `y=416`; `y=0` for the inactive tab |
| Menu frame | outline `137,137,137`, inner light `231,231,231`, inner shadow `190,190,190` | `deskbar.png` submenu at `x=711`, `y=276`, `y=736` |
| Menu selection | gradient `147,147,147` → `163,163,163`, bottom line `137,137,137` | `deskbar.png` `x=1000`, `y=278..296` |
| Deskbar logo strip | gradient `247,247,247` → `220,220,220` | `apps-1.png` `x=1148`, `y=0..23` |
| Deskbar tray | `194,194,194` | `apps-1.png` `x=1148`, `y=26..47` |
| Deskbar window row | gradient `235,235,235` → `209,209,209`, separator `184,184,184` | `apps-1.png` `x=1148`, `y=49..69` |
| Deskbar tray separator | `165,165,165` | `apps-1.png` `x=1148`, `y=48` |
| Deskbar / menu outer edge | `137,137,137` with a light line inside | `apps-1.png` `x=1016..1017` |

Two rules fell out of the measurements rather than being chosen:

- **A border strip is shaded in screen space, not relative to the window.** Read
  top to bottom, or left to right, every border is `163, 246, 232, 214` and then
  its far end, as if lit from the top left.
- **A tab's gradient is a property of the look, not of the colour.** The yellow
  and the grey tab both run from `tint(fill, 0.39)` to `fill`.

## What B.QS does differently, on purpose

- The active window tab is the BeOS yellow. Haiku's default decorator uses it
  for the focused window too, which `apps-1.png` shows, but B.QS uses it
  unconditionally for the active window rather than following a theme.
- The Deskbar's start button is the B.QS logo, not the Haiku leaf.
- The Deskbar marks the *active window*'s row with the menu selection gradient.
  Haiku does not; B.QS does because its rows are windows rather than
  applications, so the focused one is worth pointing out.
- Menus are painted by the shell. Haiku uses real menu windows; a compositor
  cannot, because its own menus must not become windows of the host session.
