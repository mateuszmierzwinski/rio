# The display plan (E2.1)

How the GPU's pictures reach a monitor without the CPU copying them. This is the "separate plan" that row E2.1 asks for.
**Nothing here is built until Matt approves it.** Status lives in `docs/plan/devplan.csv`, not here.

## 1. What there is, and what is missing

| Part | Today | Missing |
|---|---|---|
| Display controller (DC8200) | one mode, one picture (`/dev/fb0`), a cursor, an overlay with a scaler; 60 vsyncs/s counted | changing the picture at a vsync; the vsync interrupt |
| HDMI transmitter | 1080p60 and 720p60, DVI or HDMI mode, EDID read at boot | a picture seen by a person; plugging in after boot |
| Pixel clock | a divider of PLL2, set for 1188 MHz | PLL2 runs at 1228.8 MHz, so the clock is 3.4 % fast (§3) |
| GPU and Mesa | all 16,943 chosen Khronos cases as on Linux; buffers shared as dma-bufs | a display device for Mesa to find |
| Showing a GPU picture | `tests/gpu/show` copies it: 147 ms at 1080p | no copy |

What programs need is Linux's KMS interface (`drm_mode.h`, MIT). Our Mesa build already has `VK_KHR_display` compiled in.

## 2. Facts the design rests on

Read in Mesa 26.3.2, the version we ship, and in our kernel.

1. **Mesa wants a display device besides the GPU's** (`pvr_instance.c`): any platform DRM device whose primary node has
   KMS, dumb buffers and PRIME export. It takes the first one it finds.
2. **Memory for the screen comes from the display device.** Mesa asks it for a dumb buffer (`pvr_winsys_helper.c`, as one
   long line: width = bytes, height = 1), exports it, and imports it into the GPU.
3. **Such pictures are linear.** The driver supports no other layout for sharing (`pvr_image.c`), and DC8200 reads linear.
4. **DC8200 takes one 32-bit address for a picture.** So the picture must be in one piece and below 4 GiB, with lines a
   multiple of 128 bytes. 1080p (7680) and 720p (5120) are.
5. **The GPU's buffers are past the CPU's caches** (`pvr_bo.h`), so a picture needs no flush before it is shown.
6. **Mesa's display code uses the atomic interface only**: one commit with a connector, a CRTC and a plane, then a
   page-flip event that it reads from the device. It offers FIFO, so one picture per vsync.
7. **Mesa tells the kernel when drawing ends** through a sync file put into the dma-buf (`DMA_BUF_IOCTL_IMPORT_SYNC_FILE`).
   A flip must wait for it, or a half-drawn picture is shown. We have neither that request nor its counterpart.

## 3. The pixel clock comes first

HDMI's own PLL makes 148.5 MHz from the 24 MHz crystal, while the controller sends pixels at 1228.8 / 8 = 153.6 MHz. The two
disagree by 3.4 %. I expect no stable picture on a monitor until that is fixed, though nobody has looked yet.

StarFive's Linux driver feeds the controller from the HDMI PLL instead (voutcrg `0x1C`, mux 1; `kernel/docs/DISPLAY.md` §2.4).
That is exact, and leaves PLL2, the buses and the GPU alone. **Proposal: do the same.** No voltage or PMIC change is involved.
It can be checked without a monitor: about 60.0 vsyncs a second, counted over 10 s, where 62 are expected today.

## 4. The design

**A second device, `/dev/dri/card1`**, for the display; the GPU stays `card0` and `renderD128`. `drmdev.c` is split into what
every DRM device has (opening, versions, PRIME, sync objects) and the GPU's own requests.

**Dumb buffers are `CONTIGUOUS` areas**, uncached, from the 64 MiB pool. A 1080p picture is 7.9 MiB, so a program's three
pictures take 24 MiB. The pool must lie below 4 GiB; the kernel will ask for that instead of hoping. Pictures shown go only by
handle, and the kernel checks size, pitch and offset: a program never gives the controller an address.

**One connector, one encoder, one CRTC, one primary plane.** Modes are those the transmitter has settings for, 1080p60 and
720p60, with the EDID's preferred one first. The cursor plane and the overlay wait until something needs them.

**A flip** waits for the picture's sync file, writes the address, and is done at the next vsync. The interrupt (PLIC 95) then
sends the event and releases the old picture. A picture that never finishes is bounded by the GPU's watchdog.

**Who owns the screen:** the first program to open `card1` becomes master, as on Linux. When it closes, `/dev/fb0` is shown
again, so `fbdemo` and `vncd` keep working. While a program shows its own pictures, `vncd` still sees only `/dev/fb0`.

**`card1` exists only with `minikern.hdmi=`**, as the display does now, mode 0660, group `video`.

## 5. How it is proved

- **Linux's answers:** mainline Linux has no driver for this board's HDMI transmitter (`kernel/docs/DISPLAY.md` §0), so there is no
  oracle for the hardware. For the *interface* there is: Linux's virtual display `vkms`. One test program runs on both and must
  get the same answers. It needs our oracle kernel built with `CONFIG_DRM_VKMS=m`.
- **Without a monitor:** the controller's registers read back, its vsyncs, its underflow bit, and its counters of what the
  plane fetches (64,800 bursts a 1080p picture).
- **With a monitor: only Matt can.** The board has none, and Matt is away from it. Everything else goes on meanwhile.
- **Pure parts host-tested:** properties, commit checks, mode and buffer arithmetic. Hostile requests get tests of their own.
- **Licence:** the DRM core's code is GPL and is not copied. Our side is written from `drm_mode.h` (MIT) and from what `vkms` answers.
- **Every deployed kernel passes the Go gate**, and each step is scanned with Binnacle before its commit.

## 6. The steps

Proposed rows under E2, added to the plan on approval. E2.2 stays as the final step, and depends on them.

| Row | Step | Done when | Size |
|---|---|---|---|
| E2.5 | Pixel clock from the HDMI PLL | 60.0 ± 0.1 vsyncs/s at both modes, no underflow | S |
| E2.6 | The vsync interrupt, and changing the picture at a vsync | 10,000 flips, each in one vsync, none late or lost | M |
| E2.7 | `card1`: the common DRM part split off, objects and properties | the interface test answers as on `vkms`; the GPU's ladder and Khronos cases unchanged | L |
| E2.8 | Dumb buffers, framebuffers, sharing with the GPU | a dumb buffer drawn into by the GPU; hostile requests refused | M |
| E2.9 | Atomic commits, events, sync files, master | the interface test complete; `/dev/fb0` back after a program is killed | L |
| E2.2 | Direct scanout | Mesa's `VK_KHR_display` shows T5's triangle turning at 60 pictures/s for 10 minutes, no copy | M |
| E2.10 | A picture confirmed by eye (owner: Matt) | `show`, colour order and the turning triangle seen on a monitor | S |

**The compositor (E2.3) and GL (E2.4) are not planned here.** Their shape depends on X2.1 (BeOS-style API or our own), which is
Matt's open decision.

## 7. Risks

| Risk | What then |
|---|---|
| The HDMI PLL's clock does not reach the controller (mux 1 is untried here) | keep the divider and report how far off it is; ask Matt before touching PLL2 |
| The controller does not apply a new address exactly at vsync | the fetch counters and, later, the monitor show it; StarFive's update order is the reference |
| 1080p60 fetches 498 MB/s of memory while the GPU draws | the underflow bit is checked through all of E2.2's test; 720p is the fallback |
| Splitting `drmdev.c` breaks the GPU | the ladder, the 16,943 cases and the Go gate are run again in E2.7 |

## 8. Questions for Matt

Approving the plan accepts the proposed answers.

1. **The pixel clock from the HDMI PLL (§3)?** Proposed: yes.
2. **The display off unless `minikern.hdmi=` is given?** Proposed: yes, as today.
3. **Only 1080p60 and 720p60 for now?** Proposed: yes. What monitor will it be? If it has another size, it needs its own PLL settings.
4. **Is there a monitor you can plug in when you are home?** Only E2.10 waits for it.

## 9. Matt's decisions (2026-12-20, given in conversation)

Matt approved this plan in conversation on 2026-12-20. These answers were added after the approval and replace the proposals of §8 where they differ.

1. **Pixel clock:** yes, from the HDMI transmitter's own PLL (§3).
2. **The display is on by default.** `minikern.hdmi=off` turns it off. This replaces the proposal "off unless `minikern.hdmi=`" and the
   rule in §4 that `card1` exists only with `minikern.hdmi=`. The kernel also watches the transmitter's hotplug signal:
   - **plugging a monitor in** starts the display;
   - **unplugging** freezes it: scanout stops and its clocks are gated, so they waste nothing, and the picture comes back on the next plug.
   This is the new row E2.11.
3. **Modes:** 1080p60 is the default, and 720p60 is kept as the second mode.
4. **Monitor:** one is plugged in now, so EDID and the hotplug signal can be read from the board. E2.10 (seen by eye) still needs Matt.

Since the display will be on at every boot, every kernel that changes it passes the Go gate on a normal boot, with no extra options.

## 10. Matt's decisions on unplugging (2026-12-20, given in conversation)

What "freeze" means for programs, beyond the hardware freeze of §9:

1. **On unplug, programs attached to the display are paused**, and no others. Attached means holding `/dev/fb0` or
   the display device (`/dev/dri/card1`) open or mapped **for writing**, or carrying the `desktop` mark, which the
   desktop sets and its children inherit. The boot logo counts the same: a display shown since boot freezes with it.
2. **Processes carry labels by the access they have**, so the kernel can decide (row E2.12). They are read from what
   a process holds at the moment of the decision, and are shown in `/proc/<pid>/labels`:
   - `display`: the framebuffer or display device open or mapped for writing;
   - `display-reader`: open or mapped for reading only;
   - `listener`: a listening socket;
   - `desktop`: the explicit mark.
   Pausing takes `display` and `desktop`. **VNC is recognised and never paused**: `vncd` opens and maps `/dev/fb0` read
   only, and listens, so it is `display-reader` and `listener`, and goes on serving the last picture.
3. **On plug, they are resumed and asked to redraw**: SIGWINCH, and for DRM clients a hotplug event on `card1` once that
   exists (E2.7 to E2.9). Their clocks are not rewound: timers that fell due while paused fire at once, as after a
   stop and continue. Pausing is not a stop a parent can see: no SIGCHLD and no `wait` report, as with Linux's cgroup
   freezer. It shares the freezer that hibernation needs (S1.3 of `docs/power/hibernate-plan.md`).
4. **The kernel draws a boot logo** on the display as soon as it is up, before init, kept until a program writes the
   display (row E2.14). It is a placeholder "RIO" mark made in code until Matt has artwork (the name is X2.2).
5. **Under the logo, a progress bar whose block runs back and forth** (Matt, the same day), a tribute to the boot screens
   of Windows 2000 and its successors, drawn in our own shapes and colours. The kernel moves it on the display's
   refresh beat, flushing only the bar's lines, and stops it when the logo goes.
