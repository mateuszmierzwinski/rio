# rio-shot

Screenshot (Matt, 2026-12-30: "Add screenshot tool (snipping tool) with delay/no delay, region, fullscreen,
window", and "add ios-like tools - annotation, drawing, labels adding (text)"). A picture of the whole screen, of
a region of it or of one window, saved as a PNG, and a sheet to mark it up on. A window of libui.

```
rio-shot                                                    the tool's window
rio-shot -take screen|region|window [-delay SECONDS] [-show]   a picture, without the window first
```

| Option | |
|---|---|
| `-take screen` | After the delay the whole screen is saved. |
| `-take region` | After the delay the screen is read once and shown frozen, a little dimmed, over the whole screen. Dragging marks a rectangle, shown undimmed inside a thin line with its size in pixels beside it; letting go saves it. |
| `-take window` | The same frozen screen, with the window under the pointer undimmed; a click saves that window's rectangle. |
| `-delay SECONDS` | 0 to 60 whole seconds, 0 when left out. Anything else is refused with the usage. |
| `-show` | Afterwards (saved, given up or failed) the tool's window opens, with the picture as a sheet. |

On the frozen screen **Space** goes from marking a region to picking a window and back, **Escape** gives up
(nothing is saved). A drag with no area saves nothing, and marking goes on.

Without `-show` the new file's path is printed. The program ends with 0 when a picture was saved (or the tool's
window was closed), 1 when something failed, 2 for a command line that is none, 3 when the marking was given up.

## Where pictures go

`$HOME/Pictures/Screenshots/Screenshot YYYY-MM-DD at HH.MM.SS.png`, in local time (`HOME` is `/root` when it is
not set). Both folders are made when they are missing, 0755; a file is 0644. A second picture of the same second
is ` (2)`, then ` (3)`. **Nothing that is there is ever written over or deleted**: a new file is made only under
a name nothing has (a link standing under that name counts as taken, and is not followed). The one exception is
**Save** in the tool's window, which writes the marked-up picture over the file this run of the tool made itself.

A picture is saved the moment it is taken, before any markup: it is never lost to a closed window.

## The tool's window

| | |
|---|---|
| The menu bar | **File**: Open the pictures folder (starts `/usr/bin/rio-files` on it), Save, Save a copy, Quit. **Edit**: Undo, Redo, Copy path, Discard marks. **Picture**: Take picture; Whole screen, Region, Window (the one chosen is marked). |
| Row 1 | What to take: **Whole screen**, **Region**, **Window**. After how long: **None**, **3 s**, **5 s**, **10 s**. **Take picture**. Then **Save**, **Save copy**, **Copy path**, **Discard**. |
| Row 2 | The markup tools: **Pen**, **Marker**, **Arrow**, **Box**, **Text**, **Eraser**; six colours (red, yellow, green, blue, black, white); three thicknesses; **Undo**, **Redo**. |
| The sheet | The picture, scaled to fit with its proportions kept (never larger than it is), with the marks on it. |
| The line at the foot | The file's path and the picture's size in pixels; or that no picture was taken yet, that it was cancelled, or what failed. |

**Take picture** ends the program and starts it again as `rio-shot -take <mode> -delay <n> -show` (its own path
from `/proc/self/exe`, else `argv[0]`, else `/usr/bin/rio-shot`), so the window is gone from the screen before the
picture and back after it. Marks that were not saved go with the window.

| Markup | |
|---|---|
| Pen | A line drawn freehand. |
| Marker | A highlighter: wide, and laid over the picture once at a part of its colour, so what is under it stays readable and a stroke that crosses itself is no darker there. |
| Arrow, Box | Press at one end, let go at the other. One of no length is nothing. |
| Text | A click puts a caret there; typing writes the label in the chosen colour inside a thin line of the opposite shade, so it reads on any ground. **Return** finishes it, **Escape** abandons it, **BackSpace** takes a character back. A finished label is moved by dragging it with this tool. The thickness is the letters' size. |
| Eraser | Hides the mark under the pointer while the button is down. It never touches the picture. |
| Save | The picture with its marks, at the picture's full size, over the file this run made. The marks stay on the sheet and can still be changed and saved again. |
| Save copy | The same as a new file under the next free numbered name. |
| Copy path | The file's path to the clipboard. |
| Discard | Every mark gone. The picture and its file stay as they were taken. |

| On the keyboard | |
|---|---|
| `Return` | Take picture (while a label is typed: finish the label). |
| `1` `2` `3` | Whole screen, Region, Window. |
| `Ctrl+Z` | Undo. `Ctrl+Shift+Z` or `Ctrl+Y`: Redo. |
| `Ctrl+S` | Save. |
| `Escape` | Shuts an open menu; abandons a label being typed. |

## How it is made

Marks are kept as a list of things (kind, colour, thickness, points or corners, words) in the picture's own
pixels, and drawn into a copy of the picture at its full size; the window shows that copy scaled down, and Save
writes it. Nothing is burnt into the picture, which is what makes undo, redo, erasing and moving simple. The list
is bounded: 512 marks (erased ones count until the list is discarded), 4096 points a stroke, 255 bytes a label,
1024 steps to take back.

| File | |
|---|---|
| `shotargs` | The command line. |
| `shotname` | The folder and the file's name. |
| `fbgeom` | What `/dev/fb0` says of itself, checked; its pixels as a picture. |
| `winlist` | The display server's status file and window list, read warily. |
| `geom` | Drags, cuts, fitting, the window's places as the picture's. |
| `picker` | Marking a region or a window on the frozen screen. |
| `marks`, `render`, `editor`, `keytext` | The marks, their drawing, the tools, and keys as text. |
| `panel` | Where things stand in the tool's window. |
| `store` | The files on the disk. |
| `screen` | The framebuffer device and the signal to the display server. |
| `pick`, `take`, `tool`, `full`, `shot_main` | The full-screen marking window, one picture from wait to file, the tool's window, the full-screen request, `main`. |

Everything down to `screen` has no window and is tested on the host; `test/cve_test.c` holds the hostile cases.
Lines and rectangles are paint's (`apps/paint/src/draw.c`), the PNG writer is paint's (`png.c`), as
`apps/image` uses them.

**The screen is read from `/dev/fb0`** as `vncd` reads it: the two `FBIOGET` ioctls, 32-bit XRGB only, a shared
read-only mapping from the device's start. The mouse pointer is on a plane of the display's own and is not in
the picture. When the desktop is composed by page flips the display server copies the shown buffer into
`/dev/fb0` once a second; `rio-shot` asks it (SIGWINCH) to copy the screen there at once and waits for its window
list, written after that copy, before it reads. "No delay" is about a fifth of a second.

**The windows' places** come from the display server: `SIGWINCH` to the pid in the first line of
`/run/displayd.status`, then `/run/displayd.shot-windows` (waited for up to half a second), one line a window, the
topmost first, `X Y WIDTH HEIGHT`. A line that is anything else is skipped; with no list the whole screen is the
one window.

## Build and test

```
bazel test //userland/ui/apps/shot/...
sh userland/ui/apps/shot/build_board.sh        # out/rio-shot, static, for the board
./gen_binnacle.sh userland/ui/apps/shot
```
