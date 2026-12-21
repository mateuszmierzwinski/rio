// FieldSynth — the synthesized diffuse field of the `deep_field` algorithm
// (DEEP_FIELD.md §4). It turns three per-layer stereo sends into one stereo
// field: dense from its first millisecond, aperiodic, spectrally smooth, and
// with no discrete event anywhere in it.
//
// It is NOT a reverb in the usual sense. A reverb simulates an enclosure, and
// the ear finds an enclosure's walls in exactly one place: the early-reflection
// pattern. This has no early reflections at all — a velvet-noise diffuser fades
// the field in dense from the first sample instead — which is what makes the
// space read as unbounded rather than as a room (DEEP_FIELD.md §1.2).
//
// STRUCTURE
//
//   send(layer, channel) -> velvet FIR -> FDN input taps
//                                          |
//   8 delay lines (prime lengths) <-> Householder feedback + per-line damping
//                                          |
//                                          -> two orthogonal sign taps -> L/R
//
// The velvet diffuser exists because an FDN's echo density grows as t^2: alone
// it is sparsest exactly where the constraint is tightest, in the first 30 ms.
// Velvet noise is +/-1 taps at jittered positions, so it costs additions only —
// no multiplies — and it decorrelates left from right before the FDN sees them.
//
// The feedback matrix is Householder, A = I - (2/N)*ones*ones^T, which is
// unitary: the loop is lossless by construction and every decibel of decay is
// accounted for in the damping filters, where it is controlled. Stability is
// therefore structural rather than tuned — the loop gain IS the damping, and it
// is below unity for any finite T60.
//
// The delay lengths are pairwise co-prime primes: a common period would be a
// flutter echo, a pitched comb, and DEEP_FIELD.md §1.1 forbids it outright.
//
// Each line also carries a Schroeder ALLPASS inside the loop. Eight delays alone
// are a modal structure: the response repeats at the line lengths (measured
// autocorrelation 0.31 against a 0.1 bound) and its spectrum ripples (5.7 dB
// against a 3 dB bound) — audible as a pitched, metallic tail. An allpass has
// unity magnitude, so it changes neither the decay design nor the damping, but
// it multiplies the echo density on every pass, which is what turns a set of
// repeating delays into a field.
//
// RT-safe: every buffer is preallocated at Configure, and Process does no
// allocation, no locking and no I/O. FEEDBACK PATH: this target compiles
// strictly (no -ffast-math), like the biquad — reassociating a feedback
// recurrence moves its poles.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_FIELD_SYNTH_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_FIELD_SYNTH_H_

#include <array>
#include <cstddef>
#include <cstdint>

#include "third_party/c/audiologic/core/config.h"
#include "third_party/c/audiologic/core/dsp/band_split.h"
#include "third_party/c/audiologic/core/dsp/biquad.h"
#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

// Distance layers: near, mid, far. Three rather than one so the field has depth
// gradations instead of a single wet blob (DEEP_FIELD.md §3).
inline constexpr std::size_t kFieldLayers = 3;

// FDN size and delay-line capacity. The longest line is 3469 samples, so 4096
// gives a power-of-two ring with room to spare.
inline constexpr std::size_t kFdnLines = 8;
inline constexpr std::size_t kFdnCapacity = 4096;
inline constexpr std::size_t kAllpassCapacity = 512;

// Velvet diffuser: 30 ms, one independent sequence per channel per layer, so left
// and right never share a tap position — shared taps are mono energy, and the
// field's mid/side balance is set deliberately in Render.
//
// EVERY SEQUENCE USES A DIFFERENT TAP COUNT. Velvet noise places one tap per grid
// interval, which is what guarantees its density — and that grid is a period. With
// one grid shared by every sequence their combs land on the same lags and add:
// the measured autocorrelation was 0.39 at 4.0 ms, exactly 8 grid intervals, four
// times the bound. Different counts put each sequence's comb somewhere else.
inline constexpr std::size_t kVelvetSpan = 1440;   // 30 ms at 48 kHz
inline constexpr std::size_t kVelvetMaxTaps = 96;  // >= 2000 events/s throughout
inline constexpr std::size_t kVelvetSequences = kFieldLayers * kStereo;

// The path that reaches the ears directly is ONE dense sequence per channel, not
// one per layer through an allpass chain.
//
// The chain was the periodicity: an allpass's impulse response is an echo train
// at its own length, and the measured autocorrelation peaks landed exactly on
// those lengths and their differences (174 = 263 - 89, and so on) — never on the
// delay lengths the defect report attributed them to. Discrete diffusers cannot
// be made dense by adding more of them; only a dense random tap set can, and its
// autocorrelation falls as 1/sqrt(taps) with no structure at all.
inline constexpr std::size_t kEarlySpan = 1920;  // 40 ms
inline constexpr std::size_t kEarlyTaps = 300;   // 7500 events/s

// FieldSend is one layer's stereo send into the field.
struct FieldSend {
  f32 left = 0.0f;
  f32 right = 0.0f;
};

using FieldSends = std::array<FieldSend, kFieldLayers>;

class FieldSynth {
 public:
  // Configure sets the field's decay time and its width, and rebuilds the
  // velvet sequences from a fixed seed (so a given build is reproducible and
  // testable). Non-RT.
  //
  // t60_seconds is the low-frequency decay; treble decays kHfRatio times faster,
  // which is the statistic of a large real space and the reason long settings
  // read as vast rather than metallic. envelopment scales the field's side
  // component: 1 is maximally ear-decorrelated, 0 a frontal wash.
  // `target` selects the playback profile (DEEP_FIELD.md M4): speakers get a
  // gentler side component and a lighter rear colour, for the same crosstalk
  // reasons as the immersive algorithm's profiles; headphones get both in full.
  void Configure(f32 t60_seconds, f32 envelopment, RenderTarget target);

  // Reset clears all delay, filter and diffuser state.
  void Reset();

  // Process pushes one sample of each layer's stereo send, plus the single copy
  // that feeds the direct-to-ears diffuser, and returns the field's stereo
  // output. RT-safe.
  StereoSample Process(const FieldSends& sends, const FieldSend& early);

 private:
  // VelvetSequence is one +/-1 tap set: positions into the diffuser's ring and
  // the sign carried by each.
  struct VelvetSequence {
    std::array<std::size_t, kVelvetMaxTaps> offset{};
    std::array<f32, kVelvetMaxTaps> sign{};
    std::size_t count = 0;
  };

  // The early path's own, much denser tap set.
  struct EarlySequence {
    std::array<std::size_t, kEarlyTaps> offset{};
    std::array<f32, kEarlyTaps> sign{};
  };

  void BuildVelvet(std::uint32_t seed);
  void BuildInjection(std::uint32_t seed);
  void BuildDamping(f32 t60_seconds);
  f32 Diffuse(std::size_t sequence, f32 x);
  f32 Convolve(const VelvetSequence& taps, std::size_t sequence) const;
  f32 ReadLine(std::size_t line);
  f32 Allpass(std::size_t line, f32 x);
  f32 EarlyDiffuse(std::size_t channel, f32 x);
  f32 Colour(std::size_t channel, f32 x);
  void Balance(f32& left, f32& right);
  void InjectAndAdvance(const std::array<f32, kFdnLines>& input,
                        std::array<f32, kFdnLines>& tapped);

  std::array<VelvetSequence, kVelvetSequences> velvet_{};
  // One dense sequence per channel for the path that reaches the ears directly,
  // with its own ring: it is fed the summed layer sends, so it needs neither the
  // per-layer split nor the allpass chain that used to follow it.
  std::array<EarlySequence, kStereo> early_{};
  std::array<std::array<f32, kEarlySpan>, kStereo> early_ring_{};
  std::size_t early_pos_ = 0;
  std::array<std::array<f32, kVelvetSpan>, kVelvetSequences> velvet_ring_{};
  std::size_t velvet_pos_ = 0;

  // Per sequence, the +/-1 weight with which it drives each line. Balanced by
  // construction: an unbalanced vector leans the field to one side.
  std::array<std::array<f32, kFdnLines>, kVelvetSequences> inject_{};

  std::array<std::array<f32, kFdnCapacity>, kFdnLines> line_{};
  std::array<std::size_t, kFdnLines> line_pos_{};

  // The two longest lines are read at a slowly moving fractional delay. A fixed
  // delay recirculates its energy at exactly its own period, which is what the
  // periodicity measurement finds; moving it by a couple of samples smears that
  // period out. Only two lines, and only by +/-2 samples at well under a hertz:
  // more lines add no density and only risk audible wobble. The rate is bounded
  // so the pitch shift it implies stays far inside the tonal-safety bound —
  // depth * 2*pi*rate / fs is 1.3e-4, about a quarter of a cent.
  std::array<f32, kFdnLines> mod_phase_{};
  std::array<f32, kFdnLines> mod_rate_{};
  std::array<f32, kFdnLines> interp_state_{};
  // One Schroeder allpass per line, inside the loop, between the delay read and
  // the damping filter. Density then compounds on every recirculation instead of
  // growing linearly with time. Its length is part of the loop, which is why the
  // decay gain is computed from delay + allpass length rather than from the delay
  // alone.
  static constexpr std::size_t kLineStages = 3;
  std::array<std::array<std::array<f32, kAllpassCapacity>, kLineStages>, kFdnLines>
      allpass_{};
  std::array<std::array<std::size_t, kLineStages>, kFdnLines> allpass_pos_{};

  // The rear-ness colour (M4): three bells, applied to the FIELD only, so the
  // direct sound is never coloured. Scaled by the playback profile.
  static constexpr std::size_t kColourBells = 3;
  std::array<std::array<Biquad, kColourBells>, kStereo> colour_{};
  bool colour_on_ = false;

  // The long-term left/right balance of the field, PER BAND (M5). The field is
  // statistically centred but not exactly so — its two ears are different random
  // draws — and on a centred source the imbalance measured 2.0 dB, which is
  // audible as the space leaning. Per band rather than broadband because a lean
  // is rarely uniform across the spectrum.
  BandSplit balance_split_l_{};
  BandSplit balance_split_r_{};
  std::array<f32, kSplitBands> energy_l_{};
  std::array<f32, kSplitBands> energy_r_{};
  std::array<f32, kSplitBands> trim_l_{};
  std::array<f32, kSplitBands> trim_r_{};
  std::array<f32, kFdnLines> damp_state_{};
  std::array<f32, kFdnLines> damp_a_{};   // one-pole coefficient per line
  std::array<f32, kFdnLines> damp_g_{};   // broadband decay gain per line

  f32 side_gain_ = 0.0f;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_FIELD_SYNTH_H_
