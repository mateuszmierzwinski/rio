# rio-webcam

The camera's picture in a window (plan K10.3; Matt, 2026-12-29: a native "WebCam" app so that users can view
their camera's picture). In the Menu under Graphics.

```
rio-webcam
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

**Measured on the board (C922, 2026-12-29):** 640 x 480, 1280 x 720 and 1920 x 1080 all arrive at 28 to 29
pictures a second with none dropped. Showing 1280 x 720 MJPEG takes about two thirds of one processor: the JPEG
is decoded and scaled in software.

**Not yet:** the window does not resize; MJPEG is decoded by the processor (the JH7110 has a JPEG unit that
could do it); no sound is recorded with the picture; one camera.

Build for the board: `sh build_board.sh` (the B1 musl toolchain), then `/usr/bin/rio-webcam`; the areas policy
names it (`userland/rootfs/etc/rio/areas.d/30-windows.conf`).
