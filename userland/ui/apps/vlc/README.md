# rio-vlc

VLC on RIO's desktop (plan E4.14, Matt 2026-12-27: "Now we're ready to port VLC"): **VLC's own engine under a
window and controls of ours.** The engine is libvlc 3.0.24, built from VideoLAN's source for the board: its
readers, FFmpeg for containers and codecs, its clock, its sound through RIO's libpulse onto soundd. The window is
libui's, the bar under the picture is `src/controls.c`. No Qt, no interface of VLC's, no `vlc` program.

```
rio-vlc <file> [VLC's own options, as its command line takes them]
```

| On the bar | |
|---|---|
| the line at the top | where the film is; press or drag to seek |
| the round button | play and pause (a press on the picture does the same); a film that ended begins again |
| the clock | "0:33 / 10:34" |
| the line at the right | the volume |

Keys: Space plays and pauses, Left and Right move ten seconds, Up and Down change the volume, Escape or `q`
closes. The picture keeps 12 pixels of the window's glass around it, as every window's content does.

## How it is made

- `src/controls.c` is the bar: where things are, what a place means, how a film fits a window, the clock's
  text, the bar's picture. Pure; `bazel test //userland/ui/apps/vlc/...`.
- `src/vlc_main.c` is the player. VLC decodes each picture into memory of ours, already scaled to the window
  (libvlc's picture callbacks, BGRA), and it is copied into the window when VLC says it is due. VLC's thread
  only says what size the film wants; our thread makes the window that size, because libui waits for the
  desktop's answer on the events it reads.
- VLC itself: stage `vlc` of `tools/toolchain/build_media_musl.sh` (pinned by sha256; VideoLAN's signature
  checked when the pin was taken) into `.cache/b5/vlc-stage`. Only what RIO needs is switched on: 227 plugins,
  6.6 MB stripped. libvlc and libvlccore are LGPL-2.1-or-later and are used through libvlc's public interface;
  nothing of VLC is in this repository.
- `sh build_board.sh` builds `out/rio-vlc`.

## On the board

- `/usr/bin/rio-vlc`; `/usr/lib/libvlc.so.5`, `/usr/lib/libvlccore.so.9`, `/usr/lib/vlc/libvlc_pulse.so.0`
  and `/usr/lib/vlc/plugins/` from the stage; FFmpeg 9.1 and libpulse are the ones mpv uses, in `/usr/lib`.
- The areas policy admits it to the window and sound areas; after swapping the binary,
  `areactl -dir /etc/rio/areas.d`.

## What it does today, measured (2026-12-27, Big Buck Bunny 1080p30, H.264 with MP2 sound)

It plays, with sound, in a 960x540 picture, seeks and pauses; the film's MP3 track as a file of its own plays in
the small window a song gets (its name, the bar). **A processor decodes, and 1080p is more than
this board's four can do in time**: 90% of all of them busy, and VLC still drops pictures it decoded too late
(385 in 40 s). The pictures it shows are whole. Two of VLC's settings are fixed for that:

| Setting | Why |
|---|---|
| `--avcodec-skiploopfilter=4` | the loop filter costs a late decoder more time than it has |
| `--no-avcodec-hurry-up` | "hurrying" skips pictures the next ones are built from: the screen showed wreckage until the next key picture |

What it taught RIO's libpulse (`userland/soundd/pulse`): VLC needed five calls and six names it did not have
(`pa_sw_cvolume_multiply_scalar`, `pa_channel_map_to_name`, `pa_context_move_sink_input_by_name` and `_by_index`,
`pa_context_get_source_info_by_index`; a stream event and five property names), and it showed that
`pa_stream_get_timing_info` must be current at every ask: answered from the last periodic refresh, the latency
VLC reckons (the write index less the time played) fell without end, and VLC padded with silence, flushed, and
dropped pictures for being "5 seconds late".

## Not there yet

- **The video unit.** The JH7110's decoder does 1080p60 with the machine 96% idle (`rio-video -hw`), but it
  shows its frames on a display plane and gives no program their pixels. VLC needs them in its window: the
  unit's frames as memory the desktop's GPU can sample (NV12, converted in a shader) is the step that makes
  1080p play here.
- Opening a file from inside the program, or from Files; a place in the Menu (it needs a file to start).
- Resizing the window, full screen, subtitles, a playlist, the audio-only window showing more than the name.
