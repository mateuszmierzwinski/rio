# soundd — the sound server

Programs' streams mixed to one device, through the device's chain (plan E3.2; the design is
`docs/audio/audio-server-draft.md`). This file is about one part of it: the 3D effect and what can be set on it
(plan E3.10).

## The 3D effect

The device's chain is an optional AudioLogic stage (`third_party/c/audiologic`, Matt's, MIT) and then the volume.
**A system that was never set plays with no effect.**

`src/effect_params.{h,c}` is the one table of what a person may choose, shared by soundd and System Settings:

| Effect (key) | Shown as | Parameters (key: label, range, default) |
|---|---|---|
| `none` | None | — |
| `matrix_surround` | Matrix surround | `surround_gain`: Surround level, 0..2, 1 · `dimension`: Front to back, -1..1, 0 · output |
| `matrix_steer` | Matrix steer | `surround_gain`, `dimension` as above · `centre_width`: Centre width, 0..1, 0.3 · `panorama`: Panorama, 0..1, 0 · output |
| `echo_widener` | Echo widener | `stft_expand`: Stage width, 0..1, 0.4 · output |
| `experimental` | Experimental | `ambience_spread`: Ambience spread, 0..2, 1 · `ambience_depth`: Distance, 0.5..2, 1 · `direct_spread`: Direct sound spread, 0..1, 0 · output |
| `spectralx` | SpectralX | `spatial_mix`: Cross-feed, 0..1, 0.35 · output |

"output" is the three every algorithm has, because `Processor::Configure` reads them whatever runs: `wet` (Effect
amount, 0..1, 1), `treble_shelf_db` (Treble lift, 0..12 dB, 6) and `bass_level` (Bass level, 0.2..1, 1). The
defaults are AudioLogic's own (`core/config.h`); `stage_audiologic_test` fails when they part, and when an offered
parameter changes nothing that is played.

Left at AudioLogic's defaults, and not offered:

- **For every effect:** `haas_delay_ms` and `haas_channel` (the broadband Haas delay, off), `treble_shelf_hz` (the
  shelf's corner), `render_target` (headphones).
- **`echo_widener`:** `widen_scale`, `echo_side_gain`, `echo_mid_gain`, `steer_amount`, `steer_depth`, the tap tables
  and `alternate_tap_polarity`. The algorithm reads them, but they shape its per-band echoes, and soundd gives it no
  band table (`ProcessorConfig::bands` is empty unless a configuration file fills it), so here they change nothing
  that is played. What is heard of this effect on RIO is its direction re-staging (`stft_expand`) and the output
  stage.
- **`deep_field`** is not offered at all (Matt, E3.10). The stage still knows the name; asked for anywhere (`-a`, the
  area's word 6 from a program built before), it plays as none.

### How a choice travels

- **Heard at once: the streams area** (`src/streams.h`). After the slots the area has `effect_params_serial`,
  `effect_params_for` and `effect_param[8]`: the parameters by their place in the table, each a float's bits; the
  effect word they are meant for; and a counter bumped after a change. A mixer stores whose they are and the words,
  bumps the counter, then stores the effect word. soundd looks between periods: a new effect at once, changed
  parameters at most every 50 ms. It builds the chain again beside the one playing and swaps them between two
  periods. Every word is checked against the table (the area is any admitted program's to write): one that is no
  number is passed over, one outside its range is brought to the nearer end, and soundd stores back what it plays.
- **Programs built before these fields** map the area as it was and never look past the slots: no field moved, the
  header's `reserved` words are untouched, the version is still 1. Such a mixer asks for an effect by its word alone,
  and gets it at its defaults.
- **Kept across a restart: `/etc/rio/sound-effect.conf`**, written by Settings (beside, then renamed over), read by
  `soundd -x` when it starts:

  ```
  effect=matrix_steer
  surround_gain=1
  dimension=0
  centre_width=0.3
  panorama=0.4
  wet=1
  treble_shelf_db=6
  bass_level=1
  ```

  `effect=` comes first; a parameter left out is at its default; empty lines and `#` lines are passed over.
  Anything else (an unknown effect or parameter, a value that is no number or outside its range, a line over 63
  characters) makes the whole file damaged: soundd then starts as if it were not there, with `-a`'s effect at its
  defaults, and `-a` is `none` unless `/etc/conf.d/soundd` says otherwise. `-e <file>` names another file.

A slider's step is a rebuild of AudioLogic's processor (it has no finer way to take a value), which empties its
delay lines: a drag may be heard as short gaps in the effect, not as a smooth sweep.
