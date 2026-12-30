# The accelerant (plan E2.15)

The desktop's 2D interface, Direct2D-style in the BeOS way (Matt, 2026-12-26): whoever draws says *what*
(`src/drawlist.h`: fills, gradients, rounded shapes, soft shadows, pictures, glyphs, clips), and one renderer
in the display server puts it on the hardware.

| Part | What it is |
|---|---|
| `src/drawlist.*` | the list: items become quads, quads sharing a texture and a clip become one draw. Pure, host-tested (`bazel test //userland/ui/accel/...`) |
| `shaders/accel.vert`, `accel.frag` | the one shader pair: a quad from the list's buffer; coverage from the distance to a rounded outline, softened over one pixel (an edge) or many (a shadow) |
| `src/accel_vk.*` | the list on the GPU with Vulkan, into the display card's own buffers (VK_KHR_display) or images of its own (`offscreen`, with a snapshot to a file) |
| `src/acceldemo_main.c` | a desktop's worth of drawing, every frame listed anew: what a frame costs |

```
bazel run //userland/ui/accel:acceldemo -- -offscreen -seconds 3 -ppm /tmp/accel.ppm     # the laptop's GPU
bazel build -c opt --platforms=//platforms:riscv64_linux_musl //userland/ui/accel:acceldemo
PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1 ./acceldemo -offscreen -windows 4 -seconds 5        # the board
```

## What the board's GPU gives (2026-12-26, measured before anything was built on it)

PowerVR BXE-4-32 through Mesa 26.3.2's driver, core clock PLL2 / 3 as Linux sets it, 1280x720 offscreen:

| Scene | A frame | Frames a second |
|---|---|---|
| the wallpaper alone: one plain full-screen quad | 18.6 ms | 53 |
| wallpaper and the translucent rounded panel | 26 ms | 38 |
| four windows with shadows, tabs and bodies, the panel (82 quads, 9 draws) | 91 ms | 10.8 |
| eight windows (150 quads, 17 draws) | 146 ms | 6.7 |
| the four-window scene on the laptop's Intel GPU | 0.9 ms | 1,077 |
| a small triangle on the board (`turning -offscreen`) | 2.1 ms | 462 |

**The time is the pixels**: about 18 ms a million plain pixels and about 40 ms a million pixels of rounded or
soft-edged shading (a screen at 720p is 0.92 million, at 1080p 2.07). The CPU's part is small (2 ms to record
a draw's commands; the list itself 0.05 ms).

**So this GPU cannot repaint a screen each frame.** One plain layer at 720p is already over a frame at 60 Hz, and a
desktop is several layers deep. What follows for the design:

- Draw **what changed and nothing else**: a clip to the damage, the picture kept from the frame before.
- **What moves, moves on a plane.** The display controller scales, blends and converts as it scans, at no cost in
  time: the pointer and video are there already; a dragged window and the window in front belong there too.
- The shader's rounded path is for the pixels that need it (corners, edges, shadows), never for a window's body.
- Whether the GPU or a processor is the faster for a given area on this board is **measured, not assumed**: the
  processors copy plain pixels faster than this GPU shades them; the GPU's worth here is blur and blending done
  beside the processors, and programs that draw 3D.

## Where the GPU's time goes (validated 2026-12-26, Matt: "can that low FPS be the firmware blob?")

One full-screen quad at 1280x720, offscreen, by what the fragment shader does and whether the pipeline blends
(`ACCEL_NO_BLEND=1`, `ACCEL_NO_COLOR=1` and `-windows 99+n` / `-size w h` are the demo's switches for this):

| Fragment shader | Blending | Not blending |
|---|---|---|
| a constant colour | 7.0 ms | 9.3 ms |
| an interpolated colour | 13.3 ms | 9.6 ms |
| a texture times a colour | 15.0 ms | 11.4 ms |
| the rounded-edge arithmetic | 22.3 ms | 18.0 ms |

| Opaque layers over each other, not blending | Interpolated colour | Constant colour | No colour written at all |
|---|---|---|---|
| 1 | 14.7 ms | 9.3 ms | 10.2 ms |
| 2 | 28.3 ms | 17.7 ms | |
| 5 | 69 ms | 42 ms | |
| 9 | 123 ms | 75 ms | 84 ms |

| Size, one opaque layer | 320x180 | 640x360 | 1280x720 | 1920x1080 |
|---|---|---|---|---|
| a frame | 2.5 ms | 4.2 ms | 14.7 ms | 32 ms |

What that says:

- **RIO's kernel is not it.** The same program built on the Linux oracle (7.3.9, the same Mesa and firmware) on
  the same board: 53.5, 37.9 and 10.8 frames a second for the three scenes above; RIO: 53.2, 37.8, 10.8. The
  GPU's core clock is 409.6 MHz on both (PLL2 / 3).
- *(The next two points were read wrongly; "Solid first" below has what was found the same day: the time **is**
  shading, of every pixel of every quad, because Mesa submitted every draw as one that may discard.)*
- **Most of the time is before shading.** With no colour written a full-screen layer still takes about 9 ms:
  the rasterising and visibility stage. Shading adds about 4.5 ms a layer for an interpolated colour.
- **Hidden opaque pixels are not culled**: nine opaque layers cost nine times one, in both stages. A tile-based
  deferred renderer exists to avoid exactly that. Mesa takes the pass type from the shader alone
  (`pvr_fragment_state_save`: opaque unless it discards, reads the framebuffer or writes depth), so these draws are
  submitted as opaque; why the hardware still processes every layer is **not found yet**.
- Lower precision in the shader (`mediump`) changes nothing measurable.
- The firmware is told one power unit (`default_dusts_num_init` = the core's one cluster), which is all this
  core has (Imagination's configuration for 36.V.54.182: one cluster, one raster pipe, four ISP pipes, 16x16
  tiles). The host-side power-up of the raster units (`RGX_CR_POWER_EVENT`, the oracle's patch 0008 and RIO's
  `pvr_start.c`) is a community patch whose own constants are called guesses; Imagination's start-up code for this
  core does not use that register (its firmware powers them). Whether everything is powered is **not verified**.
- Others on the same open stack report the like (secondary reports, not measured here): a glmark2 score of 26 at
  800x600 in a desktop window, where Imagination's proprietary driver is reported at 450 to 530 on this chip; and
  a kernel patch that runs the core at 594 MHz, where mainline and RIO run it at 410.

- **A depth buffer with each quad's order as its depth changes nothing** (`ACCEL_DEPTH=1`: 1, 2 and 9 opaque
  layers cost what they cost without it), so it is not that the hardware lacks an order to cull by.
- **It is the fragment job, not the sorting into tiles** (`/proc/gpujobs`): geometry 0.3 ms for one layer and 0.6 ms
  for nine; the fragment job 7 ms and 62 ms.
- Rated: 4 pixels a clock (Imagination's figures for BXE-4-32), 1.6 gigapixels a second at 409.6 MHz. Measured:
  about 0.11 through the visibility stage, 0.07 with a trivial shader: a fifteenth to a twentieth.
- Mesa lists this core as "unsupported, not under active development"; the firmware in Imagination's repository
  for it is the one in use (same bytes).

- **It is per pixel, not per tile**: lines that touch all 3,600 tiles but cover a sixteenth of the pixels
  (`-windows 98`) take 3.4 ms, the same pixels in one block (`-windows 97`) 2.0 ms, the whole screen 14.2 ms.
  About 12 ns a pixel a layer: five of the core's clocks, where it is rated at four pixels a clock.
- **The core clock is what the clock tree says**: the GPU's own timer, read by the kernel while jobs run
  (`core_clock_measured` in `/proc/gpujobs`), gives 409,600 kHz.
- Mesa's tiles-in-flight arithmetic comes out sane for this core on paper (`PVR_DEBUG=info`: 10,240 bytes of
  shared registers, 5,120 of partitions, one phantom; four ISP tiles in flight, two when paired).
- **Not known: what the silicon does under Imagination's own driver.** Reports of it on this board (glmark2
  about 227 at 1080p) suggest a few times faster than this stack, not twenty. Running the same fill under
  StarFive's image with the proprietary driver is the measurement that would say how much there is to win.

- **Letting the firmware power the raster units is not the answer** (tried the same day, as Imagination's own
  driver configures this core on StarFive's kernel: the firmware's start-up flag `POW_RASCALDUST`, the host's
  power-event write left out or kept). Frames then "paint" in 1 ms whatever is drawn, and **the pictures are one
  flat colour**: nothing is drawn. The firmware's trace shows why it also costs 24 ms a frame: whenever the GPU
  idles it asks the power controller to switch the units off ("Units: 0x01000702"), is refused ("returned ABORT
  for last request so retrying") some 25 times, and starts again; no switch-on is ever logged. The host write
  with that mask (core 0 instead of every core bit) changes nothing either, nor does telling the firmware of more
  dusts (it says "Dusts=1" whatever it is told). The switches were taken out again.
- In the working mode the firmware says at every frame "Updating Tiles In Flight (Dusts=1,
  PartitionMask=0x00000003, ISPCtl=0x80033000)": it narrows the fragment stage to what one dust is given. Mesa
  computes more (ten partitions, four ISP tiles in flight for this core); the firmware's word is the last.
  **This is the best lead left**: whether a partition mask of 3 is right for this core, and who decides it.
  Decoded with Mesa's register description: skip-initial-headers on, **process-empty-tiles on**, sample
  position on, pipe number 3; and two pixel partitions (each holds one 16x16 tile's output registers), so the
  shading cluster works on two tiles at a time where Mesa asked for ten.

Open, in the order they would pay: the core clock (up to 1.45 times, a value to be taken from StarFive's tree);
why opaque overdraw is processed (Mesa or the power-up); what the proprietary stack does on this board for the
same scene (the ceiling).

## The same work on a processor (the software canvas, one U74 core, the same day)

| Operation | A processor | The GPU | Faster here |
|---|---|---|---|
| fill, opaque | 3.5 ms a million pixels | 18 | the processor, five times |
| copy a picture (a window's body, a wallpaper) | 5 to 6 | 18 or more | the processor, three times |
| fill, translucent | 16 | 18 | about the same |
| a picture with its alpha | 21 | 18 to 40 | about the same |
| a rounded rectangle | 4.3 | 40 | the processor |
| a window's shadow (blur 28) | 62 | 40 | the GPU, and beside the processors |
| blur (radius 12, two passes) | 238 | not measured yet | to be measured: the GPU's likeliest win |
| moving, scaling or blending a whole surface | a copy each frame | a draw each frame | **a display plane: no time at all** |

There are four processors and one GPU, and the GPU works beside them. So the accelerant's hooks, as BeOS's were,
are chosen by what the hardware is good at: **planes** for whatever moves or plays, **processors** for plain
pixels inside the damage, **the GPU** for shadows, blur and glass (made once and kept, not once a frame) and for
programs that draw 3D. One interface above them all: the draw list.

Not yet: text (a glyph atlas), pictures in the canvas's byte order without a copy at upload, a window's surface
as a texture without a copy, linear filtering, drawing only the damage, and the display server on it.
`tests/gpu/display/turning.c` still has its own copy of the display's set-up; it should use this one.

## Solid first: why it was slow, and what the renderer does about it (2026-12-26)

**The cause.** Mesa's PowerVR shader compiler (`pco_nir_pvfio.c`, `lower_isp_fb`) gives every fragment shader a
discard for helper invocations unless the shader declares `layout(early_fragment_tests) in;`. A shader that may
discard is submitted as "punch-through", and for those the GPU must run the shader on every pixel of every quad
before it knows which are seen: no hidden-surface removal, and a pixel that fails the depth test has already been
paid for. The measurements above (nine layers cost nine, with or without depth, in any order) were that.
Blending is a second cause: Mesa does it in the shader by reading the framebuffer, which makes the draw
"translucent", so a blended quad is shaded wherever it is not behind something written to depth.

**What the renderer does** (`accel_vk.c` `record_batches`, `drawlist.h` `accel_quad_solid`):

- every shader declares early tests;
- **solid quads** (a plain opaque fill or gradient with square corners; the square parts of an opaque picture,
  `accel_picture_opaque`) are drawn first, nearest first, with depth written and no blending, by two short shaders
  (`accel_solid.frag`, `accel_solid_picture.frag`);
- everything else is blended after, in the list's order, with depth tested and not written: what a solid quad
  above it hides is shed before it is shaded;
- depth is the quad's place in the list (later is nearer, nearer is smaller, compare "less");
- an opaque picture with round corners (a window) is the round whole, blended, under a column and two strips
  that are solid: only its corners are blended.

`ACCEL_ONE_PASS=1` draws every quad blended in the list's order, as before (the control; the pictures are the same).

| 1280x720, offscreen | before | solid first |
|---|---|---|
| nothing drawn (`-windows 96`) | | 586 frames a second |
| one opaque layer (`-windows 99`) | 53 | 143 |
| nine opaque layers (`-windows 107`) | 6.2 | 137 |
| the wallpaper and the panel (`-windows 0`) | 38 | 67 |
| four windows | 10.8 | 33.2 |
| eight windows | 6.3 | 17.8 |

**What a pixel still costs.** A cleared picture is stored in 1.3 ms, and a pixel that fails the depth test costs
next to nothing (eight hidden layers: 0.3 ms more), so the tile store and the visibility stage are fast: the
rating is believable. A shaded pixel costs 7 ns with the shortest shader (a constant: 9 ms a full picture before
this change, 7 now) and 15 ns with the full one. `PCO_DEBUG_PRINT=fs` shows why: the full shader is 139
instruction groups, a third of them register moves the compiler does not fold away, and **every** shader carries
about twenty groups Mesa adds after it (a sample-mask check with its own discard, coverage, the output's packing
and a guarded write). That boilerplate is the floor now, and it is Mesa's to fix: for a single-sampled target with
early tests most of it is dead.

**Still slow:** soft shadows and anything see-through are blended over all they cover (where four windows' 30 ms probably go: not measured apart), and zink's GL pays a full-picture pass every frame (gears and teapot at 33 FPS).

Two wrong turns worth knowing: the test scene's layers were see-through for a while (their colours overflowed
into the alpha byte), which looked like "binding the blended pipeline costs the pass"; and a pixel's depth can be
as fine as 1/65536 of the range, the hardware keeps them apart.

The experiment switches the earlier sections name (`ACCEL_NO_BLEND`, `ACCEL_NO_COLOR`, `ACCEL_DEPTH`) are gone:
depth is always on, and blending is per quad. `-windows 96` draws nothing; the layers of `-windows 100` and up are
opaque now.

Later the same day the cause was also removed in Mesa itself (`patches/mesa/26.3.2`, `docs/gpu/mesa-on-rio.md`):
a shader that cannot discard is given early tests by the driver, so the first bullet above is no longer needed for
other programs, and Zink's GL gained from it (gears 36 to 50 FPS). And the model that fits every figure here: a
pixel costs about 0.6 ns for each instruction group of its shader, which is the core's four pixels a clock.

With the third Mesa patch (no coverage code for a plainly single-sampled pipeline) one opaque layer is 189 frames
a second and nine are 178; four windows stay at 33, their time being in blended pixels.

With the fourth (no helper guard) and the core at 614 MHz: one opaque layer 413 frames a second, nine 407. **Four
windows are still 34 and eight 18**, whatever Mesa or the clock does: that scene's time is somewhere else, to be
found next.

**Found: the windows' time was the processor's** (2026-12-26). Recording four windows took 29 ms, and it was not
the list or the copying: in Mesa's driver every draw that followed a bind of a pipeline or a texture set made new
kernel buffers for its shaders' scratch memory (this vertex shader's `corners[6]` array is 48 bytes of it for each
of 8,192 instances: 384 KiB a draw). Mesa patch 0005 shares one allocation a stage. A push constant changed between
draws costs the same way and is not patched, so the renderer sets its one push constant once a frame and says which
quad a draw starts at by the draw's first instance.

| 1280x720, offscreen, core at 614 MHz | before 0005 | with it |
|---|---|---|
| four windows | 34 | 87 |
| eight windows | 18 | 68 |
| recording four windows | 29 ms | 2.0 ms |

What a frame of four windows still spends is 9 ms "handing over": the wait for the GPU, which is its blended
pixels (shadows, round corners, the panel).

## What the display server needs of it (E2.16, begun 2026-12-26)

- **Layers** (`accel_layer`): a texture whose pixels are premultiplied by their alpha, laid over what is there.
  displayd keeps every part of a window so (its shadow, its glass, what its program drew, its frame), so the GPU
  can take over the blending of them without any of them being made differently.
- **A picture's part uploaded again** (`accel_texture_update`), and a picture given back (`accel_texture_free`);
  192 pictures at most. Pictures are B8G8R8A8 as the canvas's words lie in memory: nothing is converted.
- **A frame read into memory** (`accel_read`): for a framebuffer of the server's own and for whoever watches.

`acceldemo -check` proves the three by pixels read back, on the laptop and on the board.

## The desktop composed by it (E2.16, 2026-12-26)

`displayd -g` composes its scene with the accelerant (`userland/ui/displayd/src/gpu.h`, `scene_list.h`,
`back_area.h`). **It is the service's default since 2026-12-27** (`/etc/conf.d/displayd`; `DISPLAYD_ARGS=""` is
every frame on a processor, as before). A processor still composes when there is no GPU, when a GPU frame fails,
and the frames that are small and plain (below).

| 1280x720, core at 614 MHz | on a processor | `-g` |
|---|---|---|
| the animated demo desktop, a frame | 49.5 ms | 22.4 ms |
| a window dragged, a frame | 31.0 ms | 17.0 ms |
| a key typed in the terminal, to its picture | 17.5 ms | 20.3 ms |
| GTK's widget factory, its spinners turning, a frame | 3.9 ms (1 late of 1,807) | 8.6 ms (30 late) |

Tried under it, each looked at over VNC and compared with a processor's picture where both can be had: the demo,
the terminal and the file manager (differing by one level of 255 in about 1% of the pixels, nowhere by more,
before and after typing and after a drag), GTK's widget factory, the menu, a drag by the tab, and a hibernation
in test mode (a snapshot and back, the desktop drawing on). **Not tried: Firefox, a hibernation through a
power-off, and a look at the monitor itself.**

- **Layers.** The scene's layers (wallpaper, each window's shadow, contents and frame, the panel) are pictures of
  the renderer's, uploaded where the scene says they changed (stamps, the part a program drew, damage no window
  made). A frame is the scene as a draw list, drawn inside the damaged area only.
- **No copy back.** displayd's back buffer lies in a named area (`core.servers.display.back`), the kernel gives
  the same pages to the GPU, and the renderer draws straight into them (`accel_open_onto`, a render pass that
  loads what is there and draws in the damaged rectangle); the part drawn is then made fresh for the processor
  and shown as before, so the framebuffer, vncd and the planes notice nothing. `acceldemo -onto <area>` proves
  it by pixels: the rectangle is the GPU's and the rest of the buffer is as it was.
- **The lens.** The scene keeps each window's patch (what lies under it, 64 pixels on the long side, blurred and
  frosted on a processor, which is cheap) and no longer stretches it to the window; the renderer does
  (`accel_glass`: the patch sampled smoothly, the veil over it, cut by a picture of the window's shape), the
  opaque middle as a solid quad. Where the lens of a window above needs the glass of one below, the scene makes
  those few thousand pixels from the lower patch (`draw_glass_from_patch`).

| The demo desktop (four windows, two animating), a frame | on a processor | `-g` |
|---|---|---|
| the lens | 23.9 ms | 1.5 ms |
| composing | 21.2 ms | |
| pictures kept in step | | 1.2 ms |
| drawing on the GPU | | 12.9 ms |
| making the part readable | | 0.7 ms |
| showing | 3.5 ms | (in the frame) |
| in all | 49.5 ms (20 frames a second) | 22.4 ms (45 frames a second) |

How it got there, each step measured: read back whole 83 ms; only changed layers uploaded and only damage read
back; a short shader for layers, the frame clipped to the damage and the glass's middle solid (drawing 55 ms to
15); drawing straight into the back buffer (reading back 27 ms to 0.9); the lens on the GPU (26 ms + 10 ms of
uploads to 1.5 + 1.2).

**The picture is the processor's**: with a terminal and the file manager open, a screenshot of each way differs
in 8,085 of 792,000 pixels, each by one level of 255, and nowhere by more. The real desktop idles at 60 frames a
second with 1.6 ms a frame; its first GPU frame takes half a second (the renderer and its pipelines are made
then).

- **Programs' surfaces where they lie.** A native program's window is pixels in a named area already; the
  renderer takes that memory as the picture (`accel_texture_onto`, a dma-buf of the pages it lies in, starting
  anywhere in a page), and what the program drew is written out of the caches where it changed
  (NAMEDAREA_IOC_FRESH, which serves both directions). Nothing is uploaded. `acceldemo -onto` proves it: a
  picture filled, drawn, changed by the program and drawn again. Wayland clients' buffers are still uploaded.
  **A picture that begins inside a page is bound at its byte offset** (`import_memory`, `vkBindImageMemory`'s
  offset): Mesa's PowerVR driver reads the row pitch of an explicit plane layout and not its offset, so the
  picture was taken from the page's start and shown shifted sideways (a 664-pixel-wide window's content lies
  2,304 bytes into a page; found 2026-12-27 with gears' window). The self-test's picture has a value of its own
  at every place since then: one colour all over could not show it.
- **Small frames on a processor.** A GPU frame costs some six milliseconds before its first pixel (commands
  recorded, handed over, waited for). When all the damage is at most 48,000 pixels and lies inside the opaque
  middle of the topmost window there (`scene_small_and_plain`: a key typed, a cursor blinking), a processor
  composes it into the same back buffer, exactly (its glass there is made from the patch), and writes it out of
  the caches for the GPU's next frame. A key to its picture: 26.4 ms before this, 20.3 with it.

**Where it is still the slower way: a part redrawn often that is not small or not plain.** GTK's widget factory
(a bare window whose spinners turn) reports 236,000 changed pixels a frame, and its buffer is uploaded:

| GTK widget factory, 30 s | on a processor | `-g` at first | `-g` now |
|---|---|---|---|
| a frame, on average | 3.9 ms | 10.3 ms | 8.6 ms |
| frames late of 1,807 | 1 | 904 | 30 |

What brought it from 904 late frames to 30: the changed parts kept apart and each drawn with a clip of its own;
no load of what is there when the frame redraws all of its rectangle (`accel_frame_in`'s `covers`); and Mesa
keeping its small buffers (patch 0006). What would end it: a Wayland client's buffer shared as native programs'
are, and its opaque region drawn solid.

Open: Firefox under `-g`; a hibernation through a power-off; Wayland clients' buffers shared instead of uploaded;
the display card showing the GPU's picture itself, which would end the last copy (`show`).

## A descriptor a frame (2026-12-27)

displayd asked the kernel for the back buffer's GPU descriptor at every GPU frame and closed it only the first
time (`renderer_of` in `displayd/src/gpu.c`: the ask stood above the "already opened" test). Its table of 1,024
was full within seconds of the first GPU frame of a boot, and from then on **no program's surface could be
shared**: each share asks for a descriptor too, the ask failed, and displayd quietly went back to uploading every
changed pixel (800,000 a frame and 25 ms of it with a film in Firefox). So the "surfaces drawn from where they
lie" of the entry above held only for the first seconds after a start, on the day it was measured too.
Found with displayd's own figures (`kill -USR1`: "0 taken") and `/proc/<pid>/fd` (996 of `/dmabuf`).
Fixed: asked once. displayd now also says why a surface is not shared (four times at most), and holds 28
descriptors with a GPU-drawn window showing. **A fallback that works is a failure nobody sees: it gets a line
in the log.**

## A window's picture that begins inside a page was copied every frame (2026-12-27)

`glinfo`, gears and the teapot are the goal's tests, and in a window they said 234 and 192 frames a second.
The display server's own figures for the same runs (`kill -USR1`, twice) said something else: **27 to 30
frames a second on the screen, two in three late, 28 to 32 ms to compose one**, and in its GPU report
"programs' surfaces drawn from where they lie: 0 taken", 0.91 pictures made a frame, 23.4 ms a frame
"keeping pictures in step". Every window's pixels were uploaded, into a new picture, every frame.

- **Why.** The renderer imports a window's part of the shared surface as a GPU buffer
  (`accel_texture_onto`). The import asked for the image's size as the driver gives it, which is rounded up
  to a page, plus the picture's offset into its first page; the driver rounds that up again and refuses an
  import larger than the buffer (`VK_ERROR_INVALID_EXTERNAL_HANDLE`). A picture that does not begin on a
  page boundary so asked for one page more than the kernel's part has, though every byte it is read from
  is there. `tests/gpu/harness/vk_image.c` (`size_to_ask`) now asks for no more than the buffer holds
  when the picture's own bytes lie within it.
- **The log said "not shared … the renderer did not take its memory" and no more.** The renderer says
  why now (`say_why_not`: the Vulkan result, the picture's number, whether it draws into the back buffer),
  four times at most.
- **After**, the same three runs: gears 221 and the teapot 197 frames a second in a window, **the display
  server 60.0 a second** (80 to 200 of 600 frames begun late), 13 ms composing, "6 taken", 0.01 pictures
  made a frame, 1.09 ms keeping pictures in step.
- **Tried first and kept, but not the cure:** the display server's GPU queue at high priority (Mesa patch
  0012, `gh_vk_options.high_priority`). Its contexts are priority 2 in the kernel; its frame rate under a
  busy client was the same 27 to 33 with it, until the import was fixed.
- **Taken back for some hours on 2026-12-30, and given again.** A client's geometry job that the GPU set
  aside for a job of higher priority read through a null address when it was taken up again: the firmware
  ended it ("it hung the GPU", GPU address 0xd0), the client lost the frame, and now and then the GPU stood
  still until the firmware's deadline (30 s then, 3 s since). Found with a 3D game in a window: about 27 such
  faults in 2,000 replayed frames with the desktop at high priority, none in 8,000 at the usual one, none
  with the desktop stopped or with two clients of equal priority. The cause was the kernel's own setting of
  2026-12-28 that lets the firmware switch contexts in the middle of a job: for geometry work the storing
  and reloading is Mesa's (its context store and resume tasks), which nothing had run before, since Linux
  never asks for the switch. The kernel now asks for it for transfer and fragment work only (plan K10.14):
  none in 10,000 replayed frames with the desktop at high priority. `/proc/gpujobs` counts such jobs
  (`ended_by_firmware`, `ended_cause`); `ACCEL_USUAL_PRIORITY=1` is the usual priority, to compare.
- **What to take from it:** a client's frame counter says what the client drew, not what reached the
  screen. The display server's figures are the test of the path, and belong beside every windowed run.

## Programs draw through it: the list (E2.17, begun 2026-12-27)

The desktop's own programs (rio-files, the terminal, settings, the panel) still rasterise on a processor:
libui draws with the canvas into the window's pixels. Their whole vocabulary is small, counted over libui
and the programs: `canvas_round_rect` 36 times, `canvas_fill` 18, `canvas_text` 16, `canvas_fill_over` 6,
`canvas_triangle` 4, and a picture here and there. Said as a list, the display server's renderer draws
them and the program rasterises nothing. Two steps are in, both pure and tested on the host:

| Step | Where | What is proved |
|---|---|---|
| 1. The list | `userland/ui/canvas/src/list.h` | Items of one fixed size (56 bytes, no pointers) and a pool for the words: as it will lie in a window's shared memory. `canvas_list_replay` draws a list with the canvas and is the reference: **a replayed list is, pixel for pixel, what the calls drew** (`list_test`). A list is read as untrusted: a kind that is none, words outside the pool, a font that is not the server's are skipped and the rest drawn. |
| 2. The quads | `src/fromlist.h`, `canvas/src/glyphs.h` | `accel_from_list` turns a list into the renderer's quads: a fill a quad, a rounded rectangle a shape quad, **each glyph a quad over a glyph atlas**, where a glyph is rasterised once and kept by font, code point, size and quarter of a pixel (the canvas rasterises every glyph every time it is drawn). A kept glyph is the coverage the canvas would blend (`fromlist_test`). |

| 3. On the board | `src/listdemo_main.c`, `build_listdemo.sh` | A window's worth of list (a ground, a bar, five rounded rectangles, eight runs of words at four sizes) drawn by the GPU offscreen and read back, beside its replay: **0.17 levels a channel on average, 48 at worst, 302 of 153,600 pixels more than 24 off**, all on glyph and corner edges (`refs/ui/2026-12-27-a-list-on-the-gpu-and-its-software-picture.png`: the GPU's above, the software's below). 16 items became 94 quads in 14 draws, 85 glyphs kept. |

| 4a. Said while drawing | `canvas/src/list.h` (`canvas_saying`), `canvas.c`, `shapes.c`, `text.c` | **A program that draws as before says its list as it goes.** A window is named (`canvas_saying(list, &window)`), and from then on each `canvas_fill`, `canvas_fill_over`, `canvas_round_rect`, `canvas_triangle` and `canvas_text` into its pixels adds its item, as well as drawing. A canvas made over a part of the window (the file manager's rows) needs nothing: where it lies is told from its first pixel, and its items are placed there and cut to it (an item carries its clip; 80 bytes now). A call that draws with other calls says once (a rounded rectangle is not its rows). No call site in libui or the programs changes. The said list replays to the picture that was drawn (`list_test`), and `accel_from_list` cuts each item to its clip inside the frame's (`fromlist_test`). A font carries which of the system's it is (`CANVAS_FONT_*`). |

| 4b. On the desktop | `protocol/window_proto.h` (`REQ_SAY`), `displayd/src/clients.c`, `scene_list.c`, `gpu.c`, `libui/src/ui.c` | **A program's window drawn by the display server from the list it said.** libui: `ui_draw_begin` / `ui_draw_end` around a redraw of all the content keep the list at the top of the program's surface and say it; with `RIO_SAY=1` only, the opt-in while this is new. displayd copies the list out of the program's memory as the request is taken, checking where it lies and how much it claims (`copy_said`; hostile sayings are a test), draws the window's body from it where its pixels would be, cut to the body, with the system's four fonts and one atlas for all windows, and no longer keeps that window's pixels in step on the GPU. A triangle is rasterised once into the atlas and drawn as a glyph is. A font says which of the system's it is by its file (`canvas_font_is`); words in any other font are not said, and then the window is not. `kill -USR2 <displayd>` draws said windows from their pixels, and again from their lists: **rio-files, the same window at the same place both ways: 0.075 levels a channel on average over the screen, 436 of 921,600 pixels more than 24 off** (`refs/ui/2026-12-27-files-drawn-from-its-list-and-from-its-pixels.png`: from its list above, from its pixels below). The first try showed 0.30 and narrower words: the program draws in Inter and its list said font 0, which is Go. |

| 5. Said only | `canvas/src/list.h` (`canvas_saying_only`), `libui/src/ui.c`, `displayd/src/scene.c` (`scene_paint_said`), `gpu.c` | **The program rasterises nothing.** With `RIO_SAY=2` the canvas's calls between `ui_draw_begin` and `ui_draw_end` only add to the list (`canvas_text` still answers where the words end), and the request says so. displayd draws such a window on the GPU always (its small frames too), and makes its pixels itself, by replaying the list, only when a processor is about to read them: composing without the GPU, and the `USR2` control. A redraw that could not be said (too much for the list, a font that is not the system's) makes `ui_draw_end` false: saying only is given up and the caller draws again. **rio-files, 200 redraws (`RIO_FILES_REDRAWS=200 RIO_UI_FIGURES=1`): 7.9 ms each drawn, 7.4 said and drawn, 0.30 said only; displayd composing meanwhile 3.1 ms a frame with its pixels uploaded, 0.9 said only, 49 late frames of 483 against 21.** Its picture from the list against the pixels displayd made from the same list: 0.04 levels a channel on average. The table was taken again on 2026-12-28 (the kernel's cycle counter had stood still the day before) and stands: 7.3 ms, 7.1 ms, 0.29 ms; composing 2.9, 3.3 and 0.95 ms; late frames 46 to 48, 91, and 21 to 22 of 483 (`refs/ui/2026-12-27-a-said-window-what-it-costs.txt`). **Said and drawn is late twice as often as drawn**, not looked into. |

| 6. What cannot be said | `canvas/src/list.h` (`canvas_say_cannot`), `libui/src/ui.c`, `displayd/src/scene.c` | **A list is the whole of the window or it is not used.** A drawing call a list has no item for (a picture copied or scaled in, a blur, a frost, a shadow, a tab's shape) counts as dropped when it draws into the window being said, so that redraw is shown from pixels: said only, it is made once more, drawn, and the redraw after tries saying only again. rio-settings draws that way: its Desktop pane (wallpaper thumbnails) is pixels, its other panes are lists (Memory, list against pixels: 0.13 levels a channel on average over the screen). **A glass reads what is under it as pixels**: displayd paints a said-only window from its list when it lies under the patch a glass above is made from (`paint_what_lies_under`), and not otherwise. |

| 7. Words on a grid | `canvas/src/text.h` (`canvas_text_pitched`), `list.c`, `accel/src/fromlist.c`, `apps/terminal/src/term_main.c` | **The terminal says its screen.** A text item may carry a pitch (its `rect.w`): each character begins that many pixels after the last, whatever the font's advances, which is a terminal's grid. With `RIO_SAY=2` and its fonts the system's, rio-terminal says the whole window at every change (a fill for each run of one paper in a row, pitched words for each run of one ink, the bar) and paints no glyph; what cannot be said (an open menu's shadow, more than the list holds) is painted the old way for that redraw. On the board the said terminal and the painted one show the same characters at the same places (`refs/ui/2026-12-27-terminal-said-only.png`; list against pixels 0.04 levels a channel on average over the screen, 62 pixels of the window more than 24 off; with a display server that did not know the pitch and used the font's advances it was 0.25). |

| 8. The window's own pixels | `canvas/src/list.h` (`CANVAS_ITEM_PIXELS`), `canvas.c`, `accel/src/fromlist.c`, `displayd/src/scene_list.c`, `gpu.c` | **A picture in a said window.** A picture with nothing see-through, copied or laid into the window (`canvas_copy`, `canvas_draw` at full opacity), is said as "this rectangle is the window's own pixels" and is the one thing a saying program still rasterises. displayd keeps the picture of a window whose list has such an item and draws that rectangle from it, the rest from the list; a replay into the window leaves those pixels where they are. A see-through picture, a scaled one, a blur or a shadow still make the redraw pixels. **rio-settings' Desktop pane (nine thumbnails) is a list now: against its pixel picture 0.095 levels a channel on average over the screen** (`refs/ui/2026-12-27-settings-pictures-in-a-said-window.png`). |

| 9. The panel | `displayd/src/desktop.c` (`desktop_panel_glass`, `desktop_panel_content`), `displayd_main.c` (`say_the_panel`), `scene.c` (`scene_say_panel`), `scene_list.c`, `gpu.c` | **displayd's own panel is a list.** Its glass (the blurred wallpaper, frosted and rounded) is a picture of its own that changes with the wallpaper and the look; the clock, the date, the meters, the taskbar and the status icons are said over it at every change and not rasterised. On a processor (composing without the GPU, the `USR2` control) the scene paints the panel from the glass and the list, as it does a said window. `DISPLAYD_PANEL_PIXELS` is the control. On the board, from its list against from pixels: 0.02 to 0.10 levels a channel over the screen (the clock and the meters move between pictures; `refs/ui/2026-12-28-the-panel-drawn-from-its-list.png`). |

Not yet: 14 draws where one would
do (a run of words breaks the batch, since glyphs sample the atlas and shapes the white pixel: a white
pixel in the atlas would join them). A said list is the whole of a window's content, which is how the file manager and the demo redraw; a
pop-up keeps its pixels; the terminal copies glyph pictures and stays on pixels until pictures are items.
**Next:** saying on by default once it has been lived with (it is `RIO_SAY=1` or `2` now); settings and
the desktop's icons and the Menu tab, which displayd draws once into the wallpaper's picture (nothing a
frame costs). **Pop-ups are not to be said**: the only program that opens them (`REQ_POPUP`) is Firefox,
whose menus are pictures its own renderer draws, as its window is; libui's menus are drawn inside the
window with the canvas's sayable calls and are said with it (`ui_menu.c` uses no shadow, blur or picture). **The round corners of a program's body** (found on the way): composing on the GPU, the three rectangles of
a body were drawn and nothing drew the corner squares between them, so a corner showed the window's glass
(seen where the content at a corner is not its paper: rio-settings' side list at the bottom left). A said
window's corners are now drawn from the fills that cover them, each as a rounded square cut to the corner
(`said_corner`; `refs/ui/2026-12-27-a-said-windows-round-corners.png`); words and small shapes inside a
corner's 12 pixels are left out. **A window drawn from its pixels has its corners too** (2026-12-28): each
is its picture as a rounded layer cut to the corner (`accel_layer_round`, `corner_of` in displayd's
`scene_list.c`); a layer with a round edge goes through the long shader, which already multiplied a
layer by its coverage.