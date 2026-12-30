# rio-music

Music (plan E4.15): a compact player of music files in RIO's own glass and theme colours, with a transport, a
ten-band equaliser and a playlist. It is a player of its kind, not a copy of any other one's skin.

```
rio-music [files or .m3u playlists...]
rio-music -version
```

The files named are put in the playlist and the first is played.

| In the window | |
|---|---|
| **Transport** | The name of what plays (the tags' "artist - title", the title alone, else the file's name), elapsed / total time, a small spectrum of the moment heard, the seek bar (a press moves the track there), **Prev**, **Play/Pause**, **Stop**, **Next**, **Shuffle**, **Repeat**, and the volume. |
| **Equaliser** | **On/Off**, five presets (Flat, Bass, Treble, Vocal, Loudness), the preamp and ten bands an octave apart: 31, 62, 125, 250, 500 Hz, 1, 2, 4, 8, 16 kHz, each -12 to +12 dB in whole dB. A slider is dragged, or moved 1 dB a notch by the wheel. |
| **Playlist** | The entries with their lengths ("--:--" until looked up, or when the file does not say), the current one in the accent colour. A press selects, a double click plays, **Delete** removes, the wheel scrolls. |
| **Menu bar** | **File**: Add files..., Open playlist..., Save playlist..., Close. **Playback**: Play/Pause, Stop, Previous, Next, Shuffle, Repeat. **Equaliser**: On, the presets. |
| **Keys** | Space play or pause; Left and Right 5 s back and on; Up and Down the volume (5%); N and P next and previous; Delete removes the selected entry. |

- **Volume** is the program's own stream volume (the sound server's gain for this stream), not the master's: the
  Mixer's fader for Music and the master work on top of it.
- **Shuffle** deals an order in which every entry plays once; with Repeat a new order is dealt when it is through.
  An entry added while shuffling gets a turn in the round that is playing.
- **Add files...** opens the file manager's chooser (`rio-files -choose open`, starting in `~/Music`), which gives
  one file a time; choosing an `.m3u` there adds its entries. The window waits while the chooser is open; the music
  plays on.
- **Playlists** are `.m3u`: a path a line, lines beginning with `#` ignored, LF or CRLF, relative paths resolved
  against the playlist's folder. At most **4096 entries** of at most 1023 bytes each; a file over 4 MiB is not read.
  A path is kept as written (`..` and all): the player only ever opens it for reading, **as a file** (FFmpeg is
  held to its `file` protocol, so a line naming a network address or another protocol does not play).
- **Settings**: the volume and the equaliser are kept in `$HOME/.config/rio/music.conf` (made with its folders when
  absent, written to a new file beside it and moved into place) and restored at start. Text, four lines
  (`volume=`, `equaliser=on|off`, `preamp=`, `bands=` ten numbers); anything else in it is passed over.

## Decoding, the equaliser, the sound: what the OS offers, and no plugins

- **Decoding is FFmpeg's**, the system's build on the board (`/opt/alpine/lib`, the same libraries `rio-video`
  links): libavformat takes the file apart, libavcodec decodes it, libswresample only makes the decoder's samples
  16-bit stereo. Whatever that FFmpeg decodes plays (MP3, FLAC, Ogg Vorbis, Opus, AAC/M4A, WAV, ...).
- **The sound goes through the sound server**: one stream of soundd (`userland/soundd/src/stream_client.{h,c}`, the
  shared area `core.servers.audio.playback`), opened **at the file's own sample rate**. Resampling to the device's
  rate, mixing with other programs, the master volume and the output's effect are the server's; the player does
  none of that itself. (Only a file at a rate outside the 8 to 192 kHz a stream takes is resampled here, to 48 kHz.)
  Pause is the stream's pause, the volume the stream's gain.
- **There are no plugins.** No input, output, effect or visualisation modules are loaded, and there is no interface
  for any: the equaliser and the spectrum are compiled in.

**Threads.** The window has its own; each track is played by a thread started for it (`player.c`): it opens the
file, then decodes, equalises and writes in chunks of 1024 frames until the end, a stop or a seek, and is waited
for before the next one starts. A third thread (`measure.c`) looks up the playlist's durations one file at a time,
so a long list does not hold the window. Between them: a few atomic words (stop, pause, seek, position, volume) and
one lock around the equaliser, the recent sound kept for the spectrum, and the title.

**How soon a band is heard.** The equaliser works on the decoded samples just before they are written, and takes
new settings before each chunk. Ahead of it at that moment are at most **4096 frames** kept in the server's ring
(half of its 8192: 85 ms at 48 kHz, 93 ms at 44.1 kHz) and the **1024-frame** chunk being written (21 to 23 ms):
about a tenth of a second, plus the sound server's own periods to the device. The filters keep their memory
through a change, so a moved band does not click; it is cleared between tracks and after a seek.

## How it is made

| File | |
|---|---|
| `src/equaliser.{h,c}` | Ten peaking biquads (RBJ's cookbook, Q 1.41) and a preamp over interleaved 16-bit or float stereo, in double precision; coefficients made again when a band or the rate changes; output saturates. Flat (or off) does not touch the samples: **bit-exact**. A band centred above 0.45 of the rate has no filter. Pure. |
| `src/playlist.{h,c}` | The list, the current entry, next and previous with repeat and shuffle (seeded, every entry once a round), `.m3u` text there and back. Pure. |
| `src/conf.{h,c}` | `music.conf`'s text there and back, defensively. Pure. |
| `src/label.{h,c}` | Clock texts, a track's name, cuts between UTF-8 characters, band and dB names. Pure. |
| `src/layout.{h,c}` | Every box of the window, what a pointer is over, knob and setting there and back, the scroll. Pure. |
| `src/heard.{h,c}` | The last 16384 frames written, so that the spectrum is of the moment heard and not of what is queued. Pure. |
| `src/store.{h,c}` | The files: read whole and bounded, written atomically. |
| `src/chooser.{h,c}` | `rio-files -choose` run with no shell between. |
| `src/media.{h,c}`, `src/measure.{h,c}`, `src/player.{h,c}` | FFmpeg: opening, durations, the playing thread. Board only. |
| `src/music_main.c`, `src/music_draw.c`, `src/app.h` | The window: events and what they do; drawing. |

The spectrum is the Sound Recorder's `wave_spectrum` (`userland/ui/apps/recorder/src/wave.{h,c}`), compiled in as
it is by `build_board.sh`.

## Building

```
bazel test //userland/ui/apps/music/...     # the six pure modules' tests; the window's files compile for the host
sh userland/ui/apps/music/build_board.sh    # out/rio-music for the board
```

On the host the three FFmpeg files are not compiled (as `rio-video`'s main is not): the host has no FFmpeg in
Bazel. The window's files are compiled there as a library, not linked.

`out/rio-music` is **dynamically linked**, as `rio-video` is: it needs the board's `libavformat.so.62`,
`libavcodec.so.62`, `libswresample.so.6` and `libavutil.so.60` in `/opt/alpine/lib` (its rpath) and the musl
loader. Everything else (libui, canvas, the stream client, the spectrum) is compiled in.

## On the board

`/usr/bin/rio-music` (`userland/ui/install_board.sh music`). It must be let into these areas
(`userland/rootfs/etc/rio/areas.d/`), then `areactl -dir /etc/rio/areas.d`:

- `10-audio.conf`: `core.servers.audio.playback`;
- `30-windows.conf`: `core.servers.display.windows` and `core.servers.display.surface.0` to `.3`.

It does not use the clipboard.

**Not yet:** the chooser gives one file a time (no multiple selection, no folders); the playlist's rows show file
names, not tags (only the playing track's tags are read); entries cannot be dragged into another order (the
list can move them, the window does not offer it); the window cannot be resized; tracks do not run into each
other without a gap (each opens its own stream); the settings file keeps the volume and the equaliser, not the
playlist, shuffle or repeat.
