# rio-paint

Paint (plan E5.2: "A paint program: pictures drawn and saved on the native toolkit"). RIO's own: a picture, white
and 640 x 480 to begin with, drawn on with the pointer and saved as a PNG file.

```
rio-paint [picture]
```

| In the window | |
|---|---|
| The menu bar | **File**: New (a white 640 x 480 picture), Open... (a PNG or JPEG, chosen with Files' chooser), Save, Save as... (PNG, the name asked with Files' chooser), Close. **Edit**: Undo, Redo, Clear (the picture made white; it can be undone). |
| The strip at the left | The tools: **Pencil** (one pixel), **Brush** (round), **Eraser** (the brush in white), **Line**, **Rectangle**, **Ellipse**, **Fill** (the area of one colour under the pointer), **Pick colour** (takes the colour under the pointer). Under them the pen's width — 1, 2, 4, 8, 16 pixels, for the brush, the eraser and the three shapes — and **Filled**: rectangles and ellipses with their inside. Holding Shift fills too. |
| The picture | Drawn on with the left button. A line, rectangle or ellipse is shown while the button is held, from where it went down to the pointer, and is the picture's when it is let go. A stroke carried outside the picture goes on where it comes back. |
| The row under it | The colour in use (under the strip) and a palette of twenty. |
| The status line | The picture's size, the tool and its width, the file's name and whether the picture changed since it was saved, what the program has to say; at the right, where the pointer is in the picture. |

| Keys | |
|---|---|
| Ctrl+N, Ctrl+O, Ctrl+S | New, Open, Save |
| Ctrl+Shift+S | Save as |
| Ctrl+Z | Undo |
| Ctrl+Y, Ctrl+Shift+Z | Redo |

**How it is made.** Four parts have no window and are tested on the host:

- `src/draw.c` — the pen's stamp, lines, rectangles, ellipses, the flood, the colour picked. Every call clips to
  the picture and takes points anywhere an `int32_t` reaches; a line draws the same pixels whatever part of it the
  picture holds. The flood is a queue, not recursion: a pixel is coloured when it enters, so the queue never holds
  more than the picture has pixels.
- `src/history.c` — undo and redo: the whole picture kept after each change. Bounded twice: 33 states at the most
  (32 steps back), and 64 MiB of them at the most, so the largest picture (1024 x 768) keeps 21 (20 steps back).
  When there is no room the oldest is let go. A shape being dragged out is drawn over the last state each time.
- `src/png.c` — the PNG writer (the repository's stb only reads): 8-bit RGB, no filter, the zlib stream as stored
  blocks, CRC-32 and Adler-32 as they should be. Nothing is compressed: a 640 x 480 picture is a 922 KB file. A
  file is written beside its name (`<name>.part`) and then put in its place, so a save that fails leaves the old
  file whole. Its test reads every file back through `picture.h` and compares the pixels.
- `src/panel.c` — where each thing stands in the window, which one a press is on, the keys that are commands, the
  status line's words.

`src/paint_main.c` is the window: libui, the menu bar (`ui_menu`), and Files' chooser run as
`rio-files -choose open|save [-name <name>] /root/Pictures` with its one line of output read as the path (as
Sound Recorder does). The window is the picture's size and is resized when a picture of another size is opened.
Keys held are followed from their own press and release events (libui's key events carry no modifiers).

```
bazel test //userland/ui/apps/paint/...      # the four pure parts
sh userland/ui/apps/paint/build_board.sh     # out/rio-paint for the board
```

**To run on the board** it needs what every windowed program needs and this directory cannot give itself:
`/usr/bin/rio-paint` among the `rw=` members of the window areas (`userland/rootfs/etc/rio/areas.d/30-windows.conf`),
and an entry in the desktop's menu (`userland/ui/displayd/src/launch.c`).

**Not yet:** nothing asks before a changed picture is closed, replaced or overwritten (the status line says
"(changed)"); a picture larger than 1024 x 768 is refused, not scrolled or scaled; the window's size is the
picture's, with no zoom; no text, no selection, no clipboard; files are not compressed; only PNG is written.
