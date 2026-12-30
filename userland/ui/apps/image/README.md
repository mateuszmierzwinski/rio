# rio-image

Image Editor (plan E5.3: "An image editor in the manner of GIMP, on the native toolkit" — layers, selections and the
usual tools on a picture, opened and saved in common formats). RIO's own program in RIO's look: a layered raster
editor, with no other product's artwork, names or layout.

```
rio-image [picture]
```

It opens at 1100 x 620 (the board's screen is 1280 x 720) with a white 800 x 600 picture, and can be made any size
from 880 x 560 up: the picture's space takes what is over.

| In the window | |
|---|---|
| The menu bar | **File**: New..., Open..., Save, Save as..., Export PNG..., Close. **Edit**: Undo, Redo, Cut, Copy, Paste (a new layer), Delete, Fill with foreground. **Select**: All, None, Invert. **Layer**: New layer, Duplicate, Delete, Raise, Lower, Merge down, Flatten image, Show or hide. **Image**: Scale image..., Canvas size..., Crop to selection, Rotate 90 right / 90 left / 180, Flip horizontal / vertical. **Colours**: Brightness and contrast..., Hue and saturation..., Levels..., Invert, Desaturate. **View**: Zoom in, Zoom out, Actual size, Fit. |
| The options' bar | The tools' **Size** (1–200), **Hardness** (0–100), **Opacity** (0–100) and **Tolerance** (0–255) as sliders, and **Filled** (rectangles and ellipses with their inside; holding Shift fills too). |
| The tools, at the left | **Select box**, **Select oval**, **Lasso** (a free polygon), **Magic wand** (the area of like colour under the pointer, by Tolerance) — each replaces the selection, adds to it with Shift held, takes from it with Control; a press with no drag selects nothing. **Move** (what is selected, with its selection; the whole layer when nothing is). **Pencil** (hard, Size wide up to 64), **Brush** (Size, Hardness), **Eraser** (to transparency). **Bucket** (fills the area of like colour, by Tolerance). **Gradient** (straight, foreground to background, over the selection). **Line**, **Rectangle**, **Ellipse**. **Pick colour** (what is seen under the pointer becomes the foreground; with Shift the background). **Zoom** (a step in at the pointer; out with Shift or Control). **Pan**. |
| The picture | What is seen of the layers together, over grey and white checks where it is see-through; the selection's edge in black and white dashes. **The tools, the fills and the colour adjustments change only what the selection covers, and only the active layer.** The wheel zooms about the pointer, 12.5% to 1600%. The right button opens a short menu (Cut, Copy, Paste, Delete, the selections). |
| The layers, at the right | The list, top layer first: a press on a row makes it the active layer, a press on its dot shows or hides it (a ring: hidden). Under it the active layer's **Opacity** and blend **Mode** (Normal, Multiply, Screen: a press goes to the next), then Add, Duplicate, Delete, Up, Down, Merge down, Flatten. The wheel moves a list longer than its room. |
| The row under the picture | The foreground and background colours (a press opens red, green, blue and alpha sliders), **Swap**, and a palette of twenty-four: a press takes one as the foreground, with Shift held as the background. |
| The status line | The picture's size, the zoom, the tool, the active layer, the file and whether the picture changed since it was saved, what the program has to say; at the right, where the pointer is in the picture. |

**The dialogs** (New, Scale image, Canvas size, the colours, the three adjustments) are sliders with Apply and
Cancel. The arrow keys move the slider whose name is lit by one (Left, Right; by ten with Shift), Up, Down and Tab go
to another, Return applies, Escape cancels — so a width is dragged roughly and then set to the pixel. An adjustment
shows on the picture while its sliders move, and Cancel puts the layer back. Scale has **Smooth** (1: bilinear, 0:
the nearest pixel); Canvas size has **Centred** (0: the picture stays at the top left).

| Keys | |
|---|---|
| Ctrl+N, Ctrl+O, Ctrl+S, Ctrl+Shift+S | New, Open, Save, Save as |
| Ctrl+Z; Ctrl+Y, Ctrl+Shift+Z | Undo; Redo |
| Ctrl+X, Ctrl+C, Ctrl+V, Delete | Cut, Copy, Paste, Delete what is selected |
| Ctrl+A, Ctrl+Shift+A, Ctrl+I | Select all, none, invert |
| Ctrl+D | Duplicate the layer |
| R, E, L, W | Select box, Select oval, Lasso, Magic wand |
| M, P, B, D | Move, Pencil, Brush, Eraser |
| F, G, I, U, O | Bucket, Gradient, Line, Rectangle, Ellipse |
| C, Z, H | Pick colour, Zoom, Pan |
| + or =, -, 1, 0 | Zoom in, out, actual size, fit |
| The arrows | Move the picture in its space |
| Escape | Shut a menu |

**Files.** Opened: the editor's own `.rimg`, PNG (with its alpha) and JPEG, the last two through the desktop's
reader (`picture.h`) as a picture of one layer. Saved: `.rimg`, which keeps every layer, or PNG — by giving the name
that ending in Save as, or with Export PNG, which leaves the picture's own file as it was. A PNG holds what is seen,
as one layer, with its alpha, uncompressed. JPEG is not written. A file is written beside its name (`<name>.part`)
and then put in its place.

## The `.rimg` file, version 1

Every number is little-endian.

| At | | |
|---|---|---|
| **Header**, 32 bytes | | |
| 0 | 4 bytes | `RIMG` |
| 4 | u32 | version: 1 |
| 8, 12 | u32, u32 | width, height in pixels |
| 16, 20 | u32, u32 | how many layers (1..64); the active layer's place (bottom = 0) |
| 24 | u32 | 0, kept for later |
| 28 | u32 | CRC-32 (PNG's) of the 28 bytes before it and of all the layer entries |
| **Layer entries**, 64 bytes each, bottom layer first, straight after the header | | |
| 0, 4 | u32, u32 | opacity 0..100; blend mode (0 Normal, 1 Multiply, 2 Screen) |
| 8 | u32 | flags: bit 0 visible, the others 0 |
| 12 | u32 | encoding of its pixels: 0 raw, 1 runs |
| 16, 24 | u64, u64 | where its pixels begin, from the file's start; how many bytes they are |
| 32 | 32 bytes | the name, ended and filled with 0 |
| **Pixels**, anywhere after the entries | | |
| raw | | width x height pixels, rows top first, each a u32 `0xAARRGGBB` with straight (not premultiplied) alpha |
| runs | | a control byte `c`, then: `c` < 128 — `c` + 1 pixels as they are; `c` >= 128 — one pixel that stands for `c` - 126 of them (2..129). The runs give exactly width x height pixels and use exactly the length. |

The selection, the view and the steps back are not in the file. The writer packs each layer as runs when that is
shorter than raw.

**The reader treats the file as hostile** (`src/rimg.c`). The version, then every size and count against the limits
below in 64-bit arithmetic that cannot overflow, the check sum, every entry's fields, every offset and length against
the bytes really there, and every run against the pixels still wanted. A run-packed layer shorter than its pixels
could possibly need is refused before memory is asked for, so a file makes the reader allocate at most about a
hundred times its own size, and never more than the limits. A refused file leaves the picture that was open, and the
status line says why (cut short, damaged, too large, a newer version, not this kind of file).

## Limits

| | |
|---|---|
| A picture's side | 8192 pixels |
| A layer | 16 megapixels (what the desktop's reader decodes at the most) |
| Layers | 64 |
| All layers together | 64 megapixels: 256 MiB of pixels |
| A file opened | 257 MiB for `.rimg`, 32 MiB for PNG and JPEG |
| Steps back | 64, and 192 MiB of them at the most |
| A lasso's corners | 4096 |
| Zoom | 12.5% to 1600% |

Besides the layers, the program keeps three buffers of the picture's size (what is seen, the active layer before the
operation under way, a stroke's cover): 12 bytes a pixel.

## How it is made

The document, and everything done to it, has no window and is tested on the host:

- `src/layers.c` — the document: layers bottom first, each straight `0xAARRGGBB` with an opacity, a blend mode, a
  name; add, duplicate, delete, raise, lower, merge down, flatten; and what is seen of them (`doc_composite`), each
  pixel mixed in integers with every division rounded to the nearest.
- `src/select.c` — the selection: one byte a pixel; rectangle, ellipse, polygon (even-odd, by pixel centres), the
  magic wand's flood (a queue, not recursion); replace, add, subtract; all, none, invert; bounds; shift.
- `src/tools.c` — the brush's soft tip and strokes as *cover*, ink put on through cover and selection
  (`tools_apply`), the bucket, the gradient, moving, cutting out and putting back. A stroke is made from what the
  layer was before it and the stroke's whole cover each time, so crossing itself does not darken it.
- `src/transform.c` — turn, mirror, scale (nearest, or bilinear weighed by alpha), resize and crop; a document
  changes whole or not at all.
- `src/adjust.c` — brightness and contrast, hue and saturation, invert, desaturate, levels; settings that ask for
  nothing give every pixel back exactly.
- `src/undo.c` — **undo and redo of every change to the picture.** A step keeps the *other* state and going back
  or forward exchanges it with the document's, so it costs its memory once. Four kinds, each as small as its
  operation allows: a **region** (the touched rectangle of one layer: strokes, fills, adjustments, moves — with the
  selection when the operation moved it), a **selection** (the mask), a **look** (a layer's opacity, mode,
  visibility), and a **document** (every layer and the selection: adding and deleting layers, merging, scaling,
  turning, cropping). Bounded twice: 64 steps and 192 MiB, the oldest let go first. A single step larger than the
  bound is not kept and the history begins again there (the status line says so) — steps only make sense one after
  another. New and Open begin the history again; the tool in use, the colours, the active layer and the view are
  not steps.
- `src/rimg.c`, `src/pngout.c` — the two files written (above). `test/rimg_test.c` is the adversarial suite: the
  file cut at every length, every bit of its header and entries flipped, lying sizes, counts, offsets and lengths,
  runs that overrun, each in a buffer of exactly its length.
- `src/zoom.c` — the zoom's steps, window to picture and back, the picture drawn over checks with the selection's
  edge. `src/layout.c` — where each thing stands, which one a press is on, sliders, the dialog, the status line's
  words. `src/commands.c` — the tools' names and the keys.
- `src/fileio.c` — whole files read (up to a limit) and written (beside, then renamed).

The window is `src/image_main.c` (events) and `src/app_*.c` (`app.h` says which does what): libui, `ui_menu`,
`ui_popup`, and Files' chooser run as `rio-files -choose open|save [-name <name>] /root/Pictures` as Paint runs it.
Keys held are followed from their own press and release events. Events are taken while there are any and the window
drawn once after them; a stroke redraws only the part of the picture it touched.

**Compiled in from other programs, not copied:** Paint's `draw.c` (the pencil's line, the line, rectangle and
ellipse tools draw their cover with its pen) and `png.c` (the CRC-32 and Adler-32), and the picture viewer's
`view.c` (where a picture stands at a zoom, and how far it may be moved). `build_board.sh` names those files where
they are; for Bazel they are the libraries `//userland/ui/apps/paint:draw`, `//userland/ui/apps/paint:png` and
`//userland/ui/apps/pictures:view`. Not used: Paint's `history.c` (whole-picture states of one canvas), its
`panel.c` (its own window) and its PNG writer (no alpha, and its chunk helpers are private: `pngout.c` is the
alpha-writing counterpart); the viewer's zoom steps (they stop at 25% and 800%).

```
bazel test //userland/ui/apps/image/...      # the twelve tested parts
sh userland/ui/apps/image/build_board.sh     # out/rio-image for the board
```

**To run on the board** it needs what every windowed program needs and this directory cannot give itself:
`/usr/bin/rio-image` among the `rw=` members of the window areas (`userland/rootfs/etc/rio/areas.d/30-windows.conf`),
an entry in the desktop's menu (`userland/ui/displayd/src/launch.c`), and its place in `userland/ui/install_board.sh`.

**Not yet:** nothing asks before a changed picture is closed or replaced (the status line says "(changed)"); layers
are all the picture's size, so what is moved past its edge is lost when the move is let go; no text tool, no layer
masks, no feathered selections; a layer cannot be renamed; the selection's edge does not march; merging down takes
the upper layer's opacity and mode and keeps the lower one's as they are; scaling down smoothly by more than half
samples four pixels, not all it covers; files are not compressed beyond runs; JPEG is not written; the system
clipboard is not used (copy and paste are within the program).
