# RIO audio — first draft

Status: **draft for discussion with Matt**, 2026-12-21. Nothing here is decided or in the plan yet.

## 1. What Matt asked for (2026-12-21)

- **One audio server.** No ALSA, no OSS, no PulseAudio, no PipeWire as systems of their own.
- **Linux programs see PulseAudio**, but only as an interface on top: a compatibility layer for porting, not
  PulseAudio's machinery. Linux's complexity is not copied.
- **An easy pipeline of pluggable stages**, so that things like AudioLogic (`$MONOREPO/src/c/audiologic`, MIT, Matt's)
  slot in.
- **Devices:** the board's own audio, and USB audio — headsets, and Matt's Sound Blaster X-Fi HD (SB1280), for
  Spotify among others.
- As for the display (`docs/gpu/display-server-draft.md`): local only, shared memory, this board only, low latency,
  low power.

## 2. The hardware (to be confirmed before anything rests on it)

| Device | What is known | To check |
|---|---|---|
| JH7110 audio blocks | I2S controllers, TDM, a PWM-DAC, SPDIF (from memory of StarFive's documents) | which of them the VisionFive 2 wires to its 3.5 mm jack, and through which codec or DAC; read from the board's schematic and Linux's device tree |
| HDMI audio | the Innosilicon HDMI transmitter takes audio over I2S | that the transmitter's audio path is wired and documented (the display already drives the transmitter, E2.5) |
| USB audio | the VL805 xHCI controller works (USB 3); headsets and the SB1280 are USB Audio Class devices | the SB1280's descriptors: class-compliant (UAC1 or UAC2), its rates and formats, from `lsusb -v` on the Linux oracle; and that our xHCI driver does **isochronous** transfers, which audio needs and storage did not |

USB audio is the larger piece of kernel work: isochronous endpoints in the xHCI driver, then a USB Audio Class driver.
The board's own path is an I2S driver plus whatever the jack's codec needs.

## 3. The shape

```
 program ── shared-memory ring (one per stream) ──┐
 program (Linux binary) ─ our libpulse ─ ring ────┤
                                                  ▼
            sound server (one process, real-time threads)
              per stream: convert → resample → volume
              mix (float32)
              master chain: [stage] → [stage] → … (EQ, AudioLogic, limiter)
              per device: convert to its format → its ring
                                                  │ DMA ring, mapped (an area)
                                                  ▼
            kernel: thin PCM drivers — I2S, HDMI, USB Audio Class — each a ring and a position
```

- **The kernel's part is thin.** A PCM driver is a DMA ring the server maps, a hardware position it can read, and an
  interrupt (or the server's own timer) per period. No mixing, no format conversion, no policy in the kernel. That is
  the part of ALSA worth keeping (the ring), without the rest (plugins, configuration files, mixer controls in a
  library).
- **Everything else is the server:** routing, mixing, resampling, volume, per-device format, hot-plug of USB devices,
  and the stage chain.
- **Streams are shared-memory rings**, as the display's connections are: a program writes samples into its stream's
  area and wakes the server on a futex when the ring was empty. No system call per buffer, and no sockets.
- **One timeline per device.** The server runs one real-time thread per output device, woken each period. It pulls
  from every stream routed there, mixes, runs the chain and writes the device ring. A late program is silence for that
  stream, never a glitch for the others.

## 4. Pluggable stages (where AudioLogic goes)

AudioLogic's DSP is already shaped for this. `audiologic::Processor` configures off the real-time path and runs
`ProcessBlock(float *interleaved, frames, channels)` on it, with no allocation, locks or I/O. Its PipeWire code is only
an adapter. A stage here is the same contract, in a small C ABI so stages can be C or C++:

```c
struct rio_audio_stage {
    int  (*configure)(void *self, uint32_t rate, uint32_t channels);      /* off the RT thread; may allocate */
    void (*process)(void *self, float *interleaved, uint32_t frames);     /* RT: no allocation, no locks, no I/O */
    uint32_t (*latency)(const void *self);                                /* frames it delays */
    int  (*set)(void *self, const char *key, const char *value);          /* a knob, off the RT thread */
};
```

- AudioLogic becomes a stage by wrapping `Processor`, with no change to its DSP, and its `set <key> <value>` CLI maps
  onto `set`.
- Chains can sit per device (headphones get AudioLogic, HDMI does not) or per stream.
- Stages are compiled for the U74 at -O3. AudioLogic's DSP is float and portable already; its hot loops are the
  candidates for U74-specific work (no SIMD here, so blocking and memory layout).

## 5. Linux programs: PulseAudio as an interface only

- We ship **our own `libpulse.so`** (and `libpulse-simple.so`), implementing the part of the API programs actually use.
  That means the simple API, and the asynchronous core API's streams, contexts, sink inputs and volume, as used by
  mpv, ffmpeg, SDL and librespot. It maps that onto the shared-memory streams.
- There is **no PulseAudio daemon**, no native protocol and no socket. A program linked against libpulse simply loads ours.
- **Licence to settle first:** PulseAudio's headers are LGPL-2.1. A compatible library has to present the same API.
  Whether writing our own implementation against that API is acceptable under RIO's MIT rules is Matt's call
  (CLAUDE.md: stop and ask when a licence is unclear).
- Programs that use ALSA directly (`libasound`) are not served at first. A `libasound` shim is possible later, on the
  same terms.
- **Spotify:** Spotify's own Linux client is built for x86-64 and arm64 only, not RISC-V. The way to Spotify here is
  librespot or spotifyd (Rust, open source, which build for riscv64): their PulseAudio back end reaches us through
  our libpulse, or a native back end for our API can be written later.

## 6. Latency and the kernel

- Target: a 5–10 ms period at 48 kHz (240–480 frames), with a ring of a few periods. That is lower than desktop Linux
  defaults, and comfortable for listening and video.
- The server's period threads need **real-time priority** (plan X1.1's "RT media" class) and **bounded kernel lock
  holds**: a 30 ms hold would have been an underrun. K4.1 brought the holds under 5 ms, so the kernel can now carry it.
- Power: when nothing plays, the server sleeps and the devices are idle; nothing ticks.

## 7. What has to exist first (kernel)

1. An I2S PCM driver for the board's own output (and HDMI audio, if wired), checked against Linux on the oracle.
2. Isochronous transfers in the xHCI driver, then a USB Audio Class driver (UAC1 first, UAC2 if the SB1280 needs it),
   with hot-plug notifications to the server.
3. A real-time scheduling class (X1.1) for the server's period threads.

## 8. Questions for Matt

1. Our own libpulse (the LGPL headers question above), or a native API only with ported programs patched?
2. Stages per device, per stream, or both? Is AudioLogic on by default for headphones?
3. Sample format inside the server: float32 throughout (AudioLogic's own) — agreed?
4. First milestone: the board's jack, or USB (the SB1280) first?
5. Is Bluetooth audio in scope at some point? It changes nothing above, but it is a stack of its own.

## 9. Matt's answers (2026-12-21)

- **AudioLogic is built into the OS as a core component**, not an add-on. Its algorithms are measured on the board, and
  the ones too expensive for the U74 are proposed for dropping. The matrix decoders are expected to stay as the cheap
  options.
- **1. Our own libpulse, clean-room**: a compatible interface written from the API's documented behaviour, not from
  PulseAudio's code. Firefox, to be ported as the main browser, uses PulseAudio.
- **2. Stages per device and per stream**, both.
- **3. float32** throughout the server.
- **4. The board's jack first**: from StarFive's published documentation.
- **5. Bluetooth audio later**: the board has no WiFi or Bluetooth of its own.

## 10. The board's jack: the JH7110 PWM-DAC (found 2026-12-21)

StarFive's I2S pages describe add-on codecs (WM8960, AC108), not the board's own jack. The board's own device tree in
mainline Linux 7.3.9 (`arch/riscv/boot/dts/starfive/jh7110-common.dtsi`, `jh7110.dtsi`, the oracle's source) says:

- The jack is driven by the **PWM-DAC** (`starfive,jh7110-pwmdac`) at `0x100b0000`, as a simple audio card named
  "StarFive-PWMDAC-Sound-Card". Its "codec" is a placeholder (`linux,spdif-dit`): there is **no codec chip**; the
  PWM outputs go through the board's analogue filter to the jack. So playback only: the jack has no microphone path.
- Clocks: syscrg `PWMDAC_APB` and `PWMDAC_CORE`; reset: syscrg `PWMDAC_APB`.
- Data: **DMA**, request line 22 on the system DMA controller (the DesignWare AXI DMAC our kernel already drives for
  memory-to-memory copies, `drivers/dmac_jh7110`; audio needs a device-paced, cyclic transfer added).
- Pins: GPIO 33 = PWMDAC left, GPIO 34 = PWMDAC right (sys pinctrl, output, drive strength 2).
- Format on the link: left-justified, the PWM-DAC as clock master.

Linux's driver (`sound/soc/starfive/jh7110_pwmdac.c`) is **GPL-2.0**, so nothing is copied from it. The register map
comes from StarFive's JH7110 technical reference manual, and the behaviour is checked as it was for the GPU and the
display: what Linux writes, traced on the oracle (`aplay` on the board's Debian), against what ours writes.
What a PWM-DAC sounds like (its bit depth and the noise of its filter) is a measurement to make, not to assume.

## 10a. The kernel's part, built (E3.1, 2026-12-21)

`/dev/pcm0` is the jack, as §3 has it: a ring, a position and a wake each period, and nothing else
(`kernel/src/kernel/pcmdev.h`):

- `PCM_SETUP` (rate, period frames, periods): 64–8192 frames a period, 2–16 periods, signed 16-bit stereo. The
  jack takes 48 kHz divided by 1 to 512 (48, 24, 16, 12, 8 kHz…), not 44.1: the server resamples.
- `mmap` offset 0 is the ring. The DMA controller's list is in memory of its own, never mapped (a program that could
  write it could have the controller read or write any memory).
- `read` of 8 bytes blocks until a period more was played and returns the count; `poll` says `EPOLLIN`. The wake is
  the DMA controller's interrupt (73), one per period, measured: 500 interrupts for 500 periods.
- `PCM_STATUS` gives the count, the position in the ring (the controller reads ahead in bursts of about 500 bytes, so
  it is coarse) and the state.
- One holder, root only. Stopping marks every list item the last and lets the channel end by itself (within two
  periods); forcing a running channel off was not obeyed, and suspending it hung the board.

`/usr/lib/rio/audio/pcmplay` plays a WAV file or a tone through it, and `pcmhostile` tries the device as an attacker
would. Evidence: `refs/audio/2026-12-21-pwmdac-oracle.txt`.

## 11. An external DAC on the 40-pin header: the PCM5102A module (Matt, 2026-12-21)

For anyone who wants better analogue output than the PWM-DAC: a PCM5102A I2S DAC module (Matt has HiLetgo's, a
purple board with a 3.5 mm line-out jack; about $12) driven by the JH7110's I2S transmitter. The PCM5102A has no
control bus: it is set by pins, so the driver is only the I2S stream, on GPIOs the board's configuration names.

**Wiring** (VisionFive 2 header positions are the Raspberry Pi's I2S positions, so Pi-style DAC boards wire the same):

| PCM5102A module | VisionFive 2 40-pin header | JH7110 | Signal |
|---|---|---|---|
| VIN | pin 2 or 4 | 5 V | supply (the module regulates its own 3.3 V) |
| GND | pin 6 (or any GND) | GND | |
| BCK | pin 12 | GPIO 38 | I2S bit clock, from the JH7110 |
| LCK | pin 35 | GPIO 63 | I2S word clock (LRCK), from the JH7110 |
| DIN | pin 40 | GPIO 44 | I2S data, from the JH7110 |
| SCK | GND (the module's solder bridge, or a wire) | | no master clock: the PCM5102A makes its own from BCK |

The module's configuration pads (on its back, usually marked H1L–H4L): **FLT low** (normal filter), **DEMP low**
(no de-emphasis), **XSMT high** (not muted), **FMT low** (I2S format). Most modules ship bridged that way. If one
plays nothing, XSMT is the first thing to check.

The header's GPIO numbers are the ones the board's own device tree uses for its other header functions (I2C on GPIO
57/58 at pins 5/3, PWM on GPIO 46/59 at pins 32/33, SPI on GPIO 48/49/52/53 at pins 23/24/19/21). Check
StarFive's 40-pin table before wiring anyway. Logic levels match: the JH7110's GPIOs are 3.3 V, as are the
module's inputs.

**Note:** pin 35 (GPIO 63) is the one the kernel's GPIO test jumpers to GPIO 60 (pin 37). Remove that jumper before
connecting the DAC.

**The driver** (to be written; nothing of Linux's GPL driver is copied):

- The JH7110's **I2S transmitter `i2stx1`** (`starfive,jh7110-i2stx1` at `0x120c0000`, data by DMA, request 48), the
  JH7110 as clock master, I2S format, 16 or 32 bits a sample, 44.1, 48 and 96 kHz (the PCM5102A takes 8–384 kHz).
- Its BCK, LRCK and data outputs routed to the configured GPIOs through the sys pin controller's output table (the
  same routing the kernel already does for HDMI's DDC, `gpio_jh7110_set_function` and the GPIOMUX output selection).
- Enabled by the board's configuration, for example `minikern.i2sdac=pcm5102:bck=38,lrck=63,din=44` in
  `/boot/cmdline.txt`. The pins are named there, not compiled in, so a different wiring is one line.
- To the sound server it is one more output device: line level (about 2 V rms), stereo, playback only.

**Observed on the oracle (2026-12-21, `refs/audio/2026-12-21-pwmdac-oracle.txt`):** rate = core clock / (256 × (CNT_N + 1)),
8-bit PWM resolution at 48 kHz (10-bit would cap it at 12 kHz). The board's jack is in effect an 8-bit DAC: fine for
system sounds and speech, and the reason the PCM5102A (§11) or USB is the way to music.
