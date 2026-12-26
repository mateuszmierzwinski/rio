# rio-video

A film player of RIO's own (Matt, 2026-12-26): the test vehicle for sound and for the hardware decoder,
outside the browser. It times every stage and prints a line a second and a table at the end.

```
rio-video [-seconds n] [-width w] [-threads n] [-noaudio] [-novideo] [-nodraw] <file>
```

| Option | What it does |
|---|---|
| `-hw` | the pictures to the video unit (`/dev/video-decoder`): FFmpeg only takes the file apart, the unit decodes, each frame goes from it to a display plane at the time the sound's clock says. No window, no conversion |
| `-novideo` | the sound alone, through libpulse to soundd |
| `-noaudio` | the pictures by the system's clock |
| `-nodraw` | pictures decoded and counted, neither converted nor shown: what the decoder alone can do |

## How it is made

- `src/video.c` decides without a file or a screen (when a picture is due, what a late decoder leaves out,
  where a film fits in a window, the stage sums); `bazel test //userland/ui/apps/video/...`.
- `src/video_main.c` is the player: a reader thread, a thread decoding pictures, one decoding sound, and the
  window's own. **The sound is the clock**: a picture later than 50 ms is not converted, and the decoder is
  told to leave pictures out when it falls behind.
- `sh build_board.sh` builds `out/rio-video`. It links **the system's FFmpeg** (Matt's word, 2026-12-26:
  through its public interface, nothing of it in this repository): the Alpine libraries of the Firefox port's
  sysroot (`.cache/ports/alpine/root`, with `ffmpeg-dev`, which `userland/ui/firefox/build_firefox.sh` fetches),
  found on the board in `/opt/alpine/lib`. Until the video unit decodes, FFmpeg decodes in software.

## On the board

- `/usr/bin/rio-video`, run with `LD_LIBRARY_PATH=/opt/alpine/lib`.
- FFmpeg's libraries and what they need (54 files, 53 MB, of the sysroot's `usr/lib`) go to `/opt/alpine/lib`:
  the closure of `libavformat.so.62`, `libavcodec.so.62`, `libswscale.so.9`, `libswresample.so.6` and
  `libavutil.so.60` by their `NEEDED` entries, less what the board has.
- The areas policy admits it to the sound and window areas (`userland/rootfs/etc/rio/areas.d`); after swapping
  the binary, `areactl -dir /etc/rio/areas.d`.

The software baseline is `refs/ui/2026-12-26-rio-video-software-baseline.txt`; with `-hw`,
`refs/ui/2026-12-26-rio-video-hardware.txt`.

**The file is read by time, not by room** (`video_may_read_on`): two seconds ahead of the film's clock for both
streams. Read until a decoder's buffer was full, the pictures' ten seconds starved the sound's six, and the sound
is the clock the pictures wait for. With `-hw` the sound starts when the unit's first picture is there.
