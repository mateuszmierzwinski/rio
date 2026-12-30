# rio-webcam

The camera's picture in a window (plan K10.3; Matt, 2026-12-29: a native "WebCam" app so that users can view
their camera's picture). In the Menu under Graphics.

```
rio-webcam [<width>x<height>]
```

| In the window | |
|---|---|
| The picture | Live from `/dev/video0`, fitted into the window on black. |
| The size button | Goes round 640 x 480, 1280 x 720 and 1920 x 1080, as far as the camera has them. |
| Take picture | The camera's largest JPEG, saved as it came into `~/Pictures` as `webcam-<date>-<time>.jpg`. |
| The line beside them | Pictures a second, the photograph just saved, or what is wrong (no camera, in use, unplugged). |

A size is shown uncompressed (YUYV, turned into pixels with no decoder) when the camera gives it at 25 a second
or more, and as MJPEG otherwise: on a Logitech C922 that is 640 x 480 uncompressed and the two larger sizes as
MJPEG. A camera pulled out is said so, and one plugged in is found again within a second.

The kernel's side is `kernel/src/kernel/usbvideo.h` (our own interface: `VIDEO_LIST`, `VIDEO_SETUP`,
`VIDEO_START`, and `read` gives one whole picture, the newest). `tests/video/camgrab` is the same without a
window.

**MJPEG is decoded by the chip's JPEG unit** (`/dev/jpeg-decoder`, plan K10.12) when it is there, by a processor
otherwise; the bar says "JPEG unit" when it is. The unit is told to scale the picture down itself as far as the
window allows (`JPEG_DECODER_SCALE`: 1080p arrives as 960 x 540, 720p as 640 x 360), and what it gives is made
pixels at exactly the size shown, each from the sample nearest its place: no scaling pass. A photograph is the
camera's own JPEG, whole, whatever the window shows.

**Measured on the board (C922, 2026-12-30), the camera sending 30 pictures a second at every size:**

| Size | Shown a second, a processor decoding | Shown a second, the JPEG unit | Of one processor |
|---|---|---|---|
| 1280 x 720 | 6 | 30 | 32% |
| 1920 x 1080 | 3 | 30 | 33% |

Where a 720p picture's 18 ms go: the unit 5, reading its picture 1, making pixels 8, into the window 4 (2 of them the
copy to the display server). The picture in the window was compared with a software decode of a frame taken seconds
before: the same picture and colours (channel means within one level).

**Not yet:** the unit's picture goes through a processor (read, made pixels, copied to the window) where the video
unit's frames are sampled by the GPU where they lie: that is what the remaining third of a processor is; the window does not resize; MJPEG is decoded by the processor (the JH7110 has a JPEG unit that
could do it); no sound is recorded with the picture; one camera.

Build for the board: `sh build_board.sh` (the B1 musl toolchain), then `/usr/bin/rio-webcam`; the areas policy
names it (`userland/rootfs/etc/rio/areas.d/30-windows.conf`).
