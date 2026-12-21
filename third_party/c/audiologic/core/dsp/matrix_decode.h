// Matrix surround decoding — algorithms D and E, the two-channel carrier
// decoded into a virtual channel bus.
//
// Both decoders assume the standard Lt/Rt encoding, i.e. that the material was
// (or plausibly could have been) matrixed:
//
//   Lt = L + kCentreEnc*C + j(kSurLead*Ls + kSurLag*Rs)
//   Rt = R + kCentreEnc*C - j(kSurLag*Ls + kSurLead*Rs)
//
// where j(.) is a 90-degree phase shift. PassiveMatrix is the sum/difference
// decoder of the original home decoders: exact, stateless apart from the
// surround conditioning, and honest about its 3 dB adjacent separation.
// SteeredMatrix adds the active part — a dominance servo and crosstalk
// cancellation — which is what turns 3 dB of separation into 25 dB and what
// makes the image move with the music.
//
// EVERYTHING IS EXPRESSED IN FOUR SIGNALS: the in-phase and quadrature branches
// of each input channel, produced by one HilbertPair per channel. That is the
// whole trick of this file. Because applying another 90 degrees to a quadrature
// branch is the negated in-phase branch (j*j = -1), every cancellation term the
// steering needs is already a linear combination of those four, and no further
// filtering is required on the audio thread.
//
// RT contract: Configure/Reset are non-RT; Decode allocates nothing and takes
// no locks. FEEDBACK PATHS: the servo's envelopes and every biquad here are
// recurrences, so this target compiles strictly (no -ffast-math).
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_MATRIX_DECODE_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_MATRIX_DECODE_H_

#include <array>
#include <cstddef>

#include "third_party/c/audiologic/core/config.h"
#include "third_party/c/audiologic/core/dsp/biquad.h"
#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

// Encoder constants. kSurLead/kSurLag are sqrt(2/3) and sqrt(1/3): the weights
// with which a surround channel is folded into the near and far carrier.
inline constexpr f32 kCentreEnc = 0.70710678f;
inline constexpr f32 kSurLead = 0.81649658f;
inline constexpr f32 kSurLag = 0.57735027f;
inline constexpr f32 kInvSqrt2 = 0.70710678f;

// Surround conditioning. The passive decoder band-limits its mono surround
// (100 Hz - 7 kHz, 4th order each end): below 100 Hz a surround channel only
// muddies the sum, and the 7 kHz limit is the original decoder's. The steered
// decoder does NOT band-limit — "the rears squelched the high frequencies" is
// the passive decoder's signature complaint, and full-band surrounds are one of
// the reasons the active decoder exists.
inline constexpr f32 kSurroundHpHz = 100.0f;
inline constexpr f32 kSurroundLpHz = 7000.0f;

// Butterworth section Qs for a 4th-order cascade.
inline constexpr f32 kButterQ1 = 0.54119610f;
inline constexpr f32 kButterQ2 = 1.30656296f;

// Steering ballistics (§4.2 of the brief). Fast enough to follow a mix, slow
// enough that it never beats the music — steering that pumps is the single most
// reported failure of consumer decoders.
inline constexpr f32 kSteerAttackMs = 8.0f;
inline constexpr f32 kSteerReleaseMs = 220.0f;
inline constexpr f32 kSteerClampDb = 45.0f;
inline constexpr f32 kSteerSlewDbPerMs = 1.5f;
// The dominance ramp: below onset the decoder stays passive, at full steer it
// cancels completely.
inline constexpr f32 kSteerOnsetDb = 3.0f;
// 15 dB, not more: a cardinal encoded surround presents exactly 15.4 dB of
// centre/surround dominance (its own passive centre estimate is not zero), so a
// ramp that only saturates past that can never fully cancel a legitimate
// surround. Measured: at 18 dB the weight topped out at 0.83 and a sixth of the
// leak survived.
inline constexpr f32 kFullSteerDb = 15.0f;
// Envelope-ratio floor. It sits far below the -60 dBFS silence floor for the
// reason the band-logic steering documents: an epsilon anywhere near the floor
// makes quiet correlated passages read as dominant and steer on nothing.
inline constexpr f32 kEnvFloor = 1e-12f;
// The slow input-balance servo: a recording mixed a decibel off-centre must not
// read as permanent left dominance.
inline constexpr f32 kBalanceTimeS = 3.0f;
inline constexpr f32 kBalanceClampDb = 3.0f;

// MatrixBus is the decoded virtual channel set.
//
// `surround_left`/`surround_right` carry the same signal in the passive decoder
// (one mono surround) and independent signals in the steered one.
//
// `centre` is NOT the centre channel. It is the centre component the decoder
// has already SUBTRACTED from `left`/`right`, which the renderer owes back —
// two speakers reproduce a discrete centre as the phantom it already was, so
// rendering it is an identity and only the accounting has to be right. Getting
// this backwards either deletes every vocal (subtract, never re-place) or
// doubles it (re-place what was never subtracted). The passive decoder removes
// nothing and leaves this at zero.
struct MatrixBus {
  f32 left = 0.0f;
  f32 right = 0.0f;
  f32 centre = 0.0f;
  f32 surround_left = 0.0f;
  f32 surround_right = 0.0f;
  // The front-domain counterpart of the surround: the same content before the
  // decoder's 90-degree rotation, and the whole of it regardless of steering.
  // It is what the fronts must give up for the surround to be PLACED rather
  // than duplicated — see matrix_render.h for why a fold-down that only adds is
  // a fold-down that is louder than the music it decodes.
  f32 front_counterpart_left = 0.0f;
  f32 front_counterpart_right = 0.0f;
  // What the steering has ALREADY removed from `left`/`right`. The bus is the
  // decoder's honest view — steered fronts really are free of the surround, and
  // that is what the separation measurement reads — but the renderer must be
  // able to reconstruct the untouched front, because how hard the servo happens
  // to be working must not change how loud the music is. Rendering the steered
  // fronts directly measured 1.8 dB of level swing as the steering moved.
  f32 front_removed_left = 0.0f;
  f32 front_removed_right = 0.0f;
};

// HilbertPair splits one channel into two paths 90 degrees apart across the
// audio band. Two 4-section allpass chains in z^-2 plus a one-sample delay on
// the in-phase branch — the standard IIR Hilbert transformer, accurate to well
// under a degree from 40 Hz to 16 kHz, which is what invariant 24 measures.
//
// The FRONT channels are taken from the in-phase branch, not from the raw
// input: fronts and surrounds have to stay phase-matched, and an allpass costs
// nothing in magnitude.
class HilbertPair {
 public:
  void Reset();

  // Process returns {in_phase, quadrature} for one input sample.
  StereoSample Process(f32 x);

 private:
  // One second-order allpass section in z^-2: y = c*(x + y2) - x2.
  struct Section {
    f32 coeff = 0.0f;
    f32 x1 = 0.0f, x2 = 0.0f, y1 = 0.0f, y2 = 0.0f;
    f32 Process(f32 x);
  };

  static constexpr std::size_t kSections = 4;
  std::array<Section, kSections> in_phase_{};
  std::array<Section, kSections> quadrature_{};
  f32 delay_ = 0.0f;
  bool built_ = false;

  void Build();
};

// PassiveMatrix is the passive decoder: C and S by sum and difference, the
// surround band-limited. The delay that places the surround behind the listener
// belongs to the renderer, which owns time placement for both algorithms.
class PassiveMatrix {
 public:
  void Configure();
  void Reset();

  // Decode returns the virtual bus for one input frame. RT-safe.
  MatrixBus Decode(f32 lt, f32 rt);

 private:
  f32 ConditionSurround(f32 s);

  std::array<Biquad, 2> highpass_{};
  std::array<Biquad, 2> lowpass_{};
};

// SteerCoordinates are the servo's output: the two dominance axes in decibels,
// left/right and centre/surround. Log domain because ratios in dB steer
// symmetrically — a 6 dB lead reads the same whichever channel holds it.
struct SteerCoordinates {
  // Balance-corrected: a recording mixed a decibel off-centre must not read as
  // permanent left dominance, so the slow trim is removed here.
  f32 left_right_db = 0.0f;
  f32 centre_surround_db = 0.0f;
  // The RAW left/right ratio, trim included. It is what identifies which
  // surround dominates, because a surround is encoded 3.01 dB louder in its own
  // side — and that asymmetry is exactly what the balance trim would remove.
  // Correcting it here made a lone Ls read as half Rs.
  f32 carrier_balance_db = 0.0f;
};

// DominanceServo measures where the energy is. Rectify, one-pole ballistics,
// log ratios, clamp, then a hard rate limit: every one of those is there
// because a servo that reacts faster than the music is the "horrible results"
// report of the source record, mechanised.
class DominanceServo {
 public:
  void Configure();
  void Reset();

  // Update runs one frame and returns the current, slewed coordinates.
  SteerCoordinates Update(const MatrixBus& passive);

  SteerCoordinates Current() const { return current_; }

 private:
  f32 Envelope(f32& state, f32 x) const;
  f32 RatioDb(f32 numerator, f32 denominator) const;
  f32 Slew(f32 current, f32 target) const;

  f32 attack_ = 0.0f;
  f32 release_ = 0.0f;
  f32 balance_ = 0.0f;
  f32 env_left_ = 0.0f, env_right_ = 0.0f;
  f32 env_centre_ = 0.0f, env_surround_ = 0.0f;
  f32 balance_db_ = 0.0f;
  SteerCoordinates current_{};
};

// DominanceWeights is how much each cardinal direction is currently steering,
// 0 (passive) to 1 (full cancellation).
struct DominanceWeights {
  f32 left = 0.0f;
  f32 right = 0.0f;
  f32 centre = 0.0f;
  f32 surround_left = 0.0f;
  f32 surround_right = 0.0f;
  // The front-domain counterpart of the surround: the same content before the
  // decoder's 90-degree rotation, and the whole of it regardless of steering.
  // It is what the fronts must give up for the surround to be PLACED rather
  // than duplicated — see matrix_render.h for why a fold-down that only adds is
  // a fold-down that is louder than the music it decodes.
  f32 front_counterpart_left = 0.0f;
  f32 front_counterpart_right = 0.0f;
  // What the steering has ALREADY removed from `left`/`right`. The bus is the
  // decoder's honest view — steered fronts really are free of the surround, and
  // that is what the separation measurement reads — but the renderer must be
  // able to reconstruct the untouched front, because how hard the servo happens
  // to be working must not change how loud the music is. Rendering the steered
  // fronts directly measured 1.8 dB of level swing as the steering moved.
  f32 front_removed_left = 0.0f;
  f32 front_removed_right = 0.0f;
};

// SteeredMatrix is the active decoder: the passive bus, then subtract from each
// output the leakage of whatever currently dominates. At zero dominance it IS
// the passive decoder; at full dominance the leak terms cancel algebraically,
// which is where the 25 dB of invariant 22 comes from.
class SteeredMatrix {
 public:
  void Configure(const ProcessorConfig& cfg);
  void Reset();

  // Decode returns the steered virtual bus for one input frame. RT-safe.
  MatrixBus Decode(f32 lt, f32 rt);

  // Weights exposes the current steering, for tests and diagnostics.
  DominanceWeights Weights() const { return weights_; }
  SteerCoordinates Coordinates() const { return servo_.Current(); }

 private:
  // Basis holds the four signals every output is a combination of.
  struct Basis {
    f32 left_in = 0.0f, right_in = 0.0f;
    f32 left_quad = 0.0f, right_quad = 0.0f;
  };

  // RearPair is the two surround signals evaluated over one branch pair. The
  // same function is evaluated over the quadrature pair (the surrounds that are
  // placed) and over the in-phase pair (their front-domain counterparts, which
  // is what the fronts must give up). Deriving the second from the first rather
  // than from the passive matrix is what keeps a steered decode from breathing:
  // when the steering cancels a leak out of the surrounds, the fronts stop
  // paying for it in the same instant.
  struct RearPair {
    f32 left = 0.0f;
    f32 right = 0.0f;
  };

  Basis Split(f32 lt, f32 rt);
  MatrixBus PassiveBus(const Basis& b) const;
  void UpdateWeights(const MatrixBus& passive);
  RearPair Rears(f32 a, f32 b) const;
  MatrixBus Cancel(const Basis& b, const MatrixBus& passive) const;
  f32 Ramp(f32 db) const;

  HilbertPair hilbert_left_{};
  HilbertPair hilbert_right_{};
  DominanceServo servo_{};
  DominanceWeights weights_{};
  f32 centre_width_ = 0.0f;
  f32 panorama_ = 0.0f;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_MATRIX_DECODE_H_
