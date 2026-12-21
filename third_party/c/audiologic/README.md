# AudioLogic's DSP, vendored (plan E3.2)

Matt's AudioLogic (`$MONOREPO/src/c/audiologic`, MIT, `LICENSE` here), its DSP core only: `src/core/config.h` and
`src/core/dsp/`, taken at monorepo commit `677da4eb242b` (2026-09-05). Built into RIO's sound server as a core
component (Matt, 2026-12-21: `docs/audio/audio-server-draft.md` §9).

The only change is the include paths (`src/c/audiologic/src/core/` → `third_party/c/audiologic/core/`). The
PipeWire adapter, the GUI, the daemon and the control socket stay in the monorepo: the server here wraps
`audiologic::Processor` as one of its stages (`userland/soundd`).

The cost of each algorithm on the U74: `refs/audio/2026-12-21-audiologic-cost.txt` (E3.3). Which of them ship
on by default is Matt's decision.

Copts, as AudioLogic's own BUILD has them: the feed-forward parts with `-ffast-math`, the IIR biquad without it
(reassociating its feedback moves the poles), `-fno-math-errno` everywhere, `-O3`. No `-march=native`: the host
build is for tests, and the board's build names the U74.
