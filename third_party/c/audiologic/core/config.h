// Pure configuration value types for the DSP core. These are plain data
// carriers (Rule 7.1 — no behaviour), owned by the core so the DSP layer never
// depends on JSON. The config adapter parses a file into a ProcessorConfig; the
// Processor translates it into pre-allocated fixed-size state at build time.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_CONFIG_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_CONFIG_H_

#include <array>
#include <string>
#include <vector>

#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

// CrossoverType selects the FIR crossover strategy.
enum class CrossoverType { kLinkwitzRiley, kButterworth };

// HaasChannel selects which output channel the broadband Haas widener delays.
enum class HaasChannel { kRight, kLeft };

// RenderTarget tells a virtual-placement algorithm what it is rendering for.
// Speakers carry acoustic crosstalk between the ears, so out-of-phase content
// reads wider but a strong anti-phase field destabilises the image and muddies
// mono-summed bass; headphones have no crosstalk, so far stronger lateral cues
// are usable. Algorithms that place nothing (the echo widener) ignore this.
enum class RenderTarget { kSpeakers, kHeadphones };

// SpatialAlgorithm selects which widening algorithm the Processor runs between
// its input and the shared output stage (Haas / HPF / shelf / limiter /
// wet-dry). kEchoWidener is the shipped, tuned default described above.
// kExperimental is the evaluation slot — the place where a candidate algorithm
// is dropped in and A/B'd live (`audiologic set spatial_algorithm experimental`)
// without disturbing the default. See core/dsp/spatial_stage.h.
// kDeepField is Algorithm C (DEEP_FIELD.md): distance and a synthesized,
// boundary-less field. It is the only algorithm here that adds energy arriving
// later than the direct sound, because distance cannot be encoded without it.
enum class SpatialAlgorithm {
  kEchoWidener,
  kExperimental,
  kDeepField,
  kMatrixSurround,
  kMatrixSteer,
  kSpectralX,
};

// BandParam is one row of the asymmetric echo table (CLAUDE.md — Full-Signal
// Per-Band Echo). Each band echoes that band of L back into L (delayed by
// l_base_ms × tap_multipliers) and R into R (by r_base_ms × tap_multipliers).
// The l/r asymmetry (cross-speaker mirror) spreads frequencies across the field.
struct BandParam {
  f32 freq_hz = 0.0f;
  f32 l_base_ms = 0.0f;
  f32 r_base_ms = 0.0f;
};

// ProcessorConfig is the fully-validated DSP configuration. Field defaults match
// config/default.json so a Processor built from a default-constructed config
// behaves identically to one built from the shipped file.
//
// Pipeline (CLAUDE.md — Full-Signal Per-Band Echo, side-focused injection):
// split L and R into 15 bands each; build 4-tap decaying echoes per channel at
// the per-channel tap delays; decompose the echoes into mid (e_L+e_R)/2 and side
// (e_L−e_R)/2 and inject them with independent gains (side = width, mid = room
// colour); broadband Haas; 10 Hz HPF; limiter; wet/dry. The echoes are sourced
// from the FULL signal, so the effect scales with the actual level.
struct ProcessorConfig {
  // Which spatial algorithm runs. Everything after it (output stage, wet/dry)
  // is shared, so the knobs below that the selected algorithm ignores simply
  // have no effect — they are not errors.
  SpatialAlgorithm spatial_algorithm = SpatialAlgorithm::kDeepField;
  // Playback the virtual-placement algorithms render for (see RenderTarget).
  RenderTarget render_target = RenderTarget::kHeadphones;
  int sample_rate_hz = kSampleRate;
  int bit_depth = 24;
  int buffer_size_frames = 2048;
  f32 wet_dry_ratio = 1.0f;                        // processed-vs-dry blend
  f32 widen_scale = 1.0f;                          // echo depth
  f32 echo_side_gain = 3.0f;   // gain of the echoes' (L−R)/2 part = WIDTH.
                               // Negative = cross-feed flavour (image flips).
  f32 echo_mid_gain = 0.0f;    // gain of the echoes' (L+R)/2 part = room colour.
                               // 0 = the centre is mathematically untouched; mid
                               // injection is what combs the centre.
  f32 haas_delay_ms = 0.0f;   // broadband widener; 0 = off. Off by default —
                              // the STFT re-stager + band logic already provide
                              // the width; Haas remains a manual extra knob.
  HaasChannel haas_channel = HaasChannel::kLeft;
  // Band-logic steering (Pro Logic-style dominance steering per band, on the
  // ECHO layer only — the dry mix is never steered). steer_amount = separation
  // contrast (panned content's echoes pushed harder toward their own side);
  // steer_depth = decorrelated (ambience) bands get deeper echoes. Centred,
  // correlated content steers to unity gains = the untouched golden sound.
  f32 steer_amount = 0.5f;
  f32 steer_depth = 0.3f;
  // STFT direction re-staging (Tier 2): per-frequency-bin pan-angle expansion,
  // coherence-gated (only directional content is re-staged; ambience keeps its
  // natural placement). 0 = stage fully bypassed (zero latency); > 0 adds
  // ~21.3 ms latency (1024-sample WOLA frame). Centred bins are the fixed point.
  f32 stft_expand = 0.4f;
  // --- Immersive reconstruction (the experimental algorithm; CLAUDE.md) ---
  // ambience_spread: how far the extracted diffuse field is taken from its
  //   original placement and dispersed around the listener. 0 = the whole stage
  //   is a mathematical identity (transparent), which is also its bypass.
  // ambience_depth: the direct/diffuse BALANCE, and so the distance control —
  //   above 1 the diffuse field comes up while the direct sound is trimmed, which
  //   pushes sources back into the space; below 1 it does the reverse and brings
  //   them forward. 1.0 is exactly neutral.
  // direct_spread: 0 leaves the DIRECT (coherent) sound bit-exactly in place —
  //   the safe default. Above 0 the direct sound's partials are dispersed in
  //   azimuth too, which is bolder and can smear timbre.
  f32 ambience_spread = 1.0f;
  f32 ambience_depth = 1.0f;
  f32 direct_spread = 0.0f;
  // --- deep_field (Algorithm C; DEEP_FIELD.md §5) ---
  // distance: where the source sits, 1 = exactly where the mix put it.
  // field_size_s: the field's low-frequency decay, i.e. how big the space is.
  // field_level_db: the field's level; at or below -40 dB it is silent, which
  //   together with distance = 1 is the stage's bit-exact bypass.
  // air: how much high-frequency absorption the DIRECT path picks up with
  //   distance (the sends always get it).
  // envelopment: the field's side energy — surrounding versus frontal.
  // recycle: reserved for the coherence-weighted send (milestone M3); it has no
  //   effect yet and is accepted so a config written for M3 stays loadable.
  f32 distance = 8.0f;
  f32 field_size_s = 12.0f;
  f32 field_level_db = -26.1f;
  f32 air = 0.22f;
  f32 envelopment = 1.0f;
  f32 recycle = 0.0f;
  // --- spectralx (Algorithm F; WHITEPAPER.md §9) ---
  // spatial_mix crossfades every band between its own channel and a delayed
  // copy of the opposite one. 0 is a true bypass: the crossover is not even
  // built, so the stage costs nothing and adds no latency.
  f32 spatial_mix = 0.35f;
  // Matrix decoding (algorithms D and E). centre_width trades the anchoring of
  // a discrete centre against a wider, more diffuse one: at 0 the centre is
  // cancelled out of the surround bus completely, at 1 it is left in it.
  // dimension tilts the front/back balance, panorama wraps front ambience into
  // the surrounds, and surround_gain is the level of the placed surround. Only
  // surround_gain applies to the passive decoder; the other three are steering
  // controls and have no meaning without a servo to steer.
  f32 centre_width = 0.3f;
  f32 dimension = 0.0f;
  f32 panorama = 0.0f;
  f32 surround_gain = 1.0f;
  // Output bass trim: the fraction of the low end that survives, as a linear
  // amplitude below kBassShelfHz. 1.0 is unity — the shelf is skipped entirely,
  // so the default cannot colour anything — and 0.3 is about -10.5 dB. It is a
  // TRIM, not a tone control: it can only take low end away, because the thing
  // it exists to fix is a synthesized field's low-frequency build-up, and a
  // boost there would feed the very problem.
  f32 bass_level = 1.0f;
  // Output treble high-shelf ("crispness"): gain_db above corner_hz, unity
  // below. Corner defaults ABOVE the vocal notch so it brightens sparkle
  // without re-touching voices. 0 dB bypasses the stage entirely.
  f32 treble_shelf_hz = 6766.0f;
  f32 treble_shelf_db = 6.0f;
  // INHARMONIC wave spacing (near-golden steps). Harmonic spacing ([1,2,4,...])
  // makes the 4 taps a periodic train = flutter echo = metallic/"robotic"
  // coloration at higher side gains; irregular spacing kills the pitched comb —
  // the same reason real rooms use diffusers and angled walls.
  std::array<f32, kTaps> tap_multipliers{{1.0f, 1.7f, 2.9f, 4.7f}};
  std::array<f32, kTaps> tap_volumes{{0.5f, 0.25f, 0.125f, 0.0625f}};
  // Alternate tap polarity (+ − + −): flattens the residual comb stack of the
  // echo train (classic diffuser trick). Live-settable for A/B.
  bool alternate_tap_polarity = true;
  // The output device the DSP feeds, by PipeWire node name. EMPTY means
  // automatic: the highest-priority real sink, which is what the routing has
  // always done. A name pins the choice, which is what Bluetooth needs — a
  // speaker you are not using can easily outrank the one you are.
  //
  // This string is passed to the routing script as an argument, so it is
  // validated as strictly as any other untrusted input (see ValidateConfig):
  // node names are ASCII identifiers, and anything else is refused rather than
  // sanitised.
  std::string output_device;
  bool hot_reload = true;
  // Whether processing was on. Session state rather than a DSP parameter — it
  // rides along with the tuning for the same reason hot_reload does: it is what
  // the user last chose, and a daemon that comes back silent after a crash is
  // indistinguishable from one that is broken.
  bool enabled = false;
  std::vector<BandParam> bands;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_CONFIG_H_
