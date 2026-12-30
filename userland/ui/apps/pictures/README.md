# rio-pictures

Pictures, the image viewer (plan E5.6: "pictures opened from the file manager, stepped through, zoomed").

```
rio-pictures [file]
```

The file named is shown, fitted to the window. The other pictures of its folder are the list it steps through, in
the order of their names (capitals and small letters together), beginning at the one named. With no file the
window says that no picture is open.

**What is a picture here:** PNG and JPEG, by their endings `.png`, `.jpg`, `.jpeg` in any case. Those are the two
formats `picture_load` (`userland/ui/canvas/src/picture.c`) decodes: its stb_image is built with `STBI_ONLY_PNG`
and `STBI_ONLY_JPEG`, so BMP, GIF and TGA files are not decoded and are not listed. A file named on the command
line with any other ending is still tried, as a list of one.

| In the window | |
|---|---|
| The menu bar | **File**: Close. **View**: Zoom in, Zoom out, Fit (marked while it is on), Actual size, Previous, Next. |
| The picture | Fitted at first: as large as the window lets it be, and never larger than it is (a small picture is shown at 100%, in the middle). Larger than the window, it is dragged with the mouse, and stops at its edges. |
| The strip at the foot | Previous and Next (faint at the list's ends), the file's name, and at the right its size in pixels, the zoom in percent, and its place: `1920 × 1080   42%   3 of 12`. |

| Key | |
|---|---|
| Left, Page Up / Right, Page Down | The picture before / after. The list has ends: it does not go round. |
| Home / End | The first / the last. |
| `+` (or `=`) / `-`, the wheel | Zoom in / out by a step: 25, 33, 50, 67, 75, 100, 125, 150, 200, 300, 400, 600, 800 percent. What is in the middle of the window stays there. |
| `0` | Fit. |
| `1` | Actual size (100%). |

The window is resized by the desktop (dragged, maximized); the picture is fitted again, or kept within its edges.
It is not made smaller than 420 x 300.

**A file that will not decode** (not a PNG or JPEG, damaged, or too large) leaves the window open and says so in
it; the others can still be stepped to.

**Limits.** What is decoded is bounded by the decoder (`picture.h`): a file of 32 MiB, 8192 pixels a side,
16 megapixels. The viewer's own arithmetic (`src/view.c`) takes a side of up to 2^20 pixels (`VIEW_SIDE_MAX`):
at 800% that is 2^23 pixels drawn, which a 32-bit number holds, and every product on the way is made in 64 bits;
a size outside 1..2^20 is no picture and nothing is drawn for it. A folder's list holds 4096 pictures.

**How it is made.** `src/view.c` is the part with no window and no file, host-tested (`test/view_test.c`): the
size and place a picture is drawn at for a zoom, a pan and a space; the pan kept between the edges; the zoom's
steps; which names are pictures, their order, and a named file that is not among them; next and previous with
their ends; a path split into folder and name; the status line's words. `src/pictures_main.c` is the window:
the picture is scaled with `canvas_scale` into the window's own pixels (the space given as a canvas of its own,
which clips), the menu bar is libui's `ui_menu`, and the window is drawn once all waiting events are taken, so a
drag's many moves make one picture.

```
bazel test //userland/ui/apps/pictures/...
sh userland/ui/apps/pictures/build_board.sh      # out/rio-pictures, for the board
```

**To be on the board it still needs** (none of it is in this directory): `rw=/usr/bin/rio-pictures` in the window
areas' policy (`userland/rootfs/etc/rio/areas.d/30-windows.conf`: the control area and the four surfaces), Files
opening pictures with it (`files_opener` in `userland/ui/apps/files/src/files.c`), and an entry in the Menu
(`userland/ui/displayd/src/launch.c`).

**Not yet:** no BMP, GIF or TGA (the decoder's choice, above); a PNG's see-through parts are shown opaque; no
turning, no slide show, no choosing a file from inside the program; the window's title stays "Pictures" (libui
has no call to change a title); scaling is bilinear on the processor at every zoom.
