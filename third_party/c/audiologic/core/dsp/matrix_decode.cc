#include "third_party/c/audiologic/core/dsp/matrix_decode.h"

#include <algorithm>
#include <cmath>

#include "third_party/c/audiologic/core/dsp/portable_math.h"

namespace audiologic {
namespace {

// POLE POSITIONS of the standard IIR Hilbert transformer pair. The section
// coefficient is the pole SQUARED — the section is y = c*(x + y[n-2]) - x[n-2],
// a second-order allpass in z^-2 — and the in-phase chain carries one extra
// sample of delay. Measured phase error with all three right: 0.14 deg at 40 Hz,
// 0.42 at 1 kHz, 0.63 at 16 kHz. Get any of the three wrong and it degrades to
// tens of degrees (using the poles unsquared measures 13 deg at 6 kHz, and
// delaying the wrong branch measures 90), which costs exactly the separation the
// steering exists to produce.
constexpr f32 kInPhasePoles[4] = {0.6923878f, 0.9360654f, 0.9882295f, 0.9987488f};
constexpr f32 kQuadraturePoles[4] = {0.4021921f, 0.8561710f, 0.9722910f, 0.9952885f};

constexpr f32 SectionCoefficient(f32 pole) { return pole * pole; }

// Leakage of each cardinal direction into the outputs it does not belong in,
// derived from the encoder equations (see the header). They are the constants
// the cancellation subtracts, so at full dominance the unwanted term is gone
// exactly rather than approximately.
//
//   centre  -> fronts:    kCentreEnc          (a centre sits at -3 dB in both)
//   centre  -> surrounds: kSurLead - kSurLag  (what survives the difference)
//   surround-> fronts:    kSurLead / kSurLag  (near and far carrier weights)
//   front   -> surrounds: kSurLead / kSurLag  (the same weights, transposed)
// One surround's level in the other's passive output: 2*kSurLead*kSurLag.
constexpr f32 kSurroundIntoSurround = 2.0f * kSurLead * kSurLag;

// A centre signal reaches both quadrature branches equally, so it appears in the
// two surround estimates with OPPOSITE signs. Cancelling it symmetrically zeroes
// one surround and doubles the other — measured as a mono source coming out 62%
// lopsided, which is how this was found.
constexpr f32 kCentreLeakIntoRear = (kSurLead - kSurLag) * kInvSqrt2;

// The carrier asymmetry of an encoded surround, in decibels:
// 20*log10(kSurLead/kSurLag) = 3.01. It is also why kSteerOnsetDb is 3 — a lone
// surround must not read as front dominance, and at the onset it is exactly at
// the threshold rather than past it.
constexpr f32 kSurroundSplitDb = 3.01f;

f32 OnePoleCoefficient(f32 ms) {
  return 1.0f - std::exp(-1.0f / (ms * kSamplesPerMs));
}

f32 Clamp(f32 v, f32 lo, f32 hi) { return v < lo ? lo : (v > hi ? hi : v); }

}  // namespace

f32 HilbertPair::Section::Process(f32 x) {
  const f32 y = coeff * (x + y2) - x2;
  x2 = x1;
  x1 = x;
  y2 = y1;
  y1 = y;
  return y;
}

void HilbertPair::Build() {
  for (std::size_t i = 0; i < kSections; ++i) {
    in_phase_[i].coeff = SectionCoefficient(kInPhasePoles[i]);
    quadrature_[i].coeff = SectionCoefficient(kQuadraturePoles[i]);
  }
  built_ = true;
}

void HilbertPair::Reset() {
  if (!built_) Build();
  for (std::size_t i = 0; i < kSections; ++i) {
    in_phase_[i] = Section{SectionCoefficient(kInPhasePoles[i]), 0.0f, 0.0f, 0.0f, 0.0f};
    quadrature_[i] =
        Section{SectionCoefficient(kQuadraturePoles[i]), 0.0f, 0.0f, 0.0f, 0.0f};
  }
  delay_ = 0.0f;
}

StereoSample HilbertPair::Process(f32 x) {
  if (!built_) Build();
  f32 a = x;
  for (Section& s : in_phase_) a = s.Process(a);
  f32 b = x;
  for (Section& s : quadrature_) b = s.Process(b);
  const f32 in_phase = delay_;
  delay_ = a;
  return StereoSample{in_phase, b};
}

void PassiveMatrix::Configure() {
  highpass_[0].SetHighpass(kSurroundHpHz, kButterQ1);
  highpass_[1].SetHighpass(kSurroundHpHz, kButterQ2);
  lowpass_[0].SetLowpass(kSurroundLpHz, kButterQ1);
  lowpass_[1].SetLowpass(kSurroundLpHz, kButterQ2);
  Reset();
}

void PassiveMatrix::Reset() {
  for (Biquad& b : highpass_) b.Reset();
  for (Biquad& b : lowpass_) b.Reset();
}

// ConditionSurround band-limits the mono surround. Applied ONLY here: the
// steered decoder deliberately leaves its surrounds full-band.
f32 PassiveMatrix::ConditionSurround(f32 s) {
  f32 v = s;
  for (Biquad& b : highpass_) v = b.Process(v);
  for (Biquad& b : lowpass_) v = b.Process(v);
  return v;
}

MatrixBus PassiveMatrix::Decode(f32 lt, f32 rt) {
  const f32 surround = ConditionSurround((lt - rt) * kInvSqrt2);
  // Centre is 0: the passive decoder takes nothing out of the fronts, so the
  // renderer owes nothing back (see MatrixBus). The surround's front-domain
  // counterpart is the difference signal itself, antisymmetric by construction.
  MatrixBus bus{lt, rt, 0.0f, surround, surround};
  bus.front_counterpart_left = surround;
  bus.front_counterpart_right = -surround;
  return bus;
}

void DominanceServo::Configure() {
  attack_ = OnePoleCoefficient(kSteerAttackMs);
  release_ = OnePoleCoefficient(kSteerReleaseMs);
  balance_ = 1.0f - std::exp(-1.0f / (kBalanceTimeS * kSampleRate));
  Reset();
}

void DominanceServo::Reset() {
  env_left_ = env_right_ = env_centre_ = env_surround_ = 0.0f;
  balance_db_ = 0.0f;
  current_ = SteerCoordinates{};
}

// Envelope is a rectifier with asymmetric ballistics: quick to follow a new
// arrival, slow to let go, so a decaying note does not hand the steering back
// to the noise floor between transients.
f32 DominanceServo::Envelope(f32& state, f32 x) const {
  const f32 magnitude = std::fabs(x);
  const f32 rate = magnitude > state ? attack_ : release_;
  state += rate * (magnitude - state);
  return state;
}

// RatioDb is the dominance between two envelopes, in decibels and clamped.
//
// There is deliberately NO "too quiet to be real" guard on the ratio: a channel
// sitting at zero while the other carries signal is the strongest dominance
// there is, and an early version that treated a tiny numerator as "no
// information" switched the steering OFF for exactly the hard-panned material it
// exists to separate. Silence in BOTH is the only case that means nothing, and
// it is handled first.
f32 DominanceServo::RatioDb(f32 numerator, f32 denominator) const {
  if (numerator < kEnvFloor && denominator < kEnvFloor) return 0.0f;
  const f32 ratio = (numerator + kEnvFloor) / (denominator + kEnvFloor);
  return Clamp(Db(ratio), -kSteerClampDb, kSteerClampDb);
}

// Slew rate-limits a coordinate. The limit is per millisecond, so it is the
// same behaviour at any sample rate.
f32 DominanceServo::Slew(f32 current, f32 target) const {
  const f32 step = kSteerSlewDbPerMs / kSamplesPerMs;
  const f32 delta = Clamp(target - current, -step, step);
  return current + delta;
}

SteerCoordinates DominanceServo::Update(const MatrixBus& passive) {
  const f32 left = Envelope(env_left_, passive.left);
  const f32 right = Envelope(env_right_, passive.right);
  const f32 centre = Envelope(env_centre_, passive.centre);
  const f32 surround = Envelope(env_surround_, passive.surround_left);
  const f32 raw_lr = RatioDb(left, right);
  balance_db_ += balance_ * (raw_lr - balance_db_);
  const f32 trim = Clamp(balance_db_, -kBalanceClampDb, kBalanceClampDb);
  current_.left_right_db = Slew(current_.left_right_db, raw_lr - trim);
  current_.carrier_balance_db = Slew(current_.carrier_balance_db, raw_lr);
  current_.centre_surround_db =
      Slew(current_.centre_surround_db, RatioDb(centre, surround));
  return current_;
}

void SteeredMatrix::Configure(const ProcessorConfig& cfg) {
  centre_width_ = cfg.centre_width;
  panorama_ = cfg.panorama;
  servo_.Configure();
  Reset();
}

void SteeredMatrix::Reset() {
  hilbert_left_.Reset();
  hilbert_right_.Reset();
  servo_.Reset();
  weights_ = DominanceWeights{};
}

SteeredMatrix::Basis SteeredMatrix::Split(f32 lt, f32 rt) {
  const StereoSample left = hilbert_left_.Process(lt);
  const StereoSample right = hilbert_right_.Process(rt);
  return Basis{left.left, right.left, left.right, right.right};
}

// PassiveBus is the same matrix PassiveMatrix implements, but taken from the
// phase-split basis and with STEREO surrounds: the quadrature branch is what
// separates Ls from Rs at all.
MatrixBus SteeredMatrix::PassiveBus(const Basis& b) const {
  MatrixBus bus;
  bus.left = b.left_in;
  bus.right = b.right_in;
  bus.centre = (b.left_in + b.right_in) * kInvSqrt2;
  bus.surround_left = kSurLead * b.left_quad - kSurLag * b.right_quad;
  bus.surround_right = kSurLag * b.left_quad - kSurLead * b.right_quad;
  return bus;
}

// Ramp converts a dominance in decibels into a cancellation weight. Nothing
// happens below the onset — a mix that merely leans is not a dominance, and
// steering on one would be the image wandering with every note.
f32 SteeredMatrix::Ramp(f32 db) const {
  if (db <= kSteerOnsetDb) return 0.0f;
  return Clamp((db - kSteerOnsetDb) / (kFullSteerDb - kSteerOnsetDb), 0.0f, 1.0f);
}

void SteeredMatrix::UpdateWeights(const MatrixBus& passive) {
  const SteerCoordinates c = servo_.Update(passive);
  weights_.left = Ramp(c.left_right_db);
  weights_.right = Ramp(-c.left_right_db);
  weights_.centre = Ramp(c.centre_surround_db);
  const f32 surround = Ramp(-c.centre_surround_db);
  // Which surround dominates is read from the CARRIER's balance, not from the
  // surround estimates: passively those two differ by half a decibel, so asking
  // them to decide is asking the leak to identify itself — the weight landed at
  // 0.5 for either input and the cancellation did half a job. The carrier knows:
  // a surround is encoded 3.01 dB louder in its own side, which is exactly the
  // full-split point.
  const f32 split = Clamp(0.5f + c.carrier_balance_db / (2.0f * kSurroundSplitDb),
                          0.0f, 1.0f);
  weights_.surround_left = surround * split;
  weights_.surround_right = surround * (1.0f - split);
}

// Rears evaluates both surround outputs over one branch pair: the passive
// quadrature matrix, then every cancellation the current dominance calls for.
// Evaluated over the quadrature branches it IS the surround output; evaluated
// over the in-phase branches it is the same content before the encoder's
// 90-degree rotation — which is the part the fronts have to give up.
//
// Deriving the second from the first, rather than from the passive matrix, is
// what stops a steered decode from breathing: when the steering cancels a leak
// out of the surrounds, the fronts stop paying for it in the same instant. With
// the two computed independently the block level swung 2.1 dB as the steering
// moved.
SteeredMatrix::RearPair SteeredMatrix::Rears(f32 a, f32 b) const {
  const f32 passive_left = kSurLead * a - kSurLag * b;
  const f32 passive_right = kSurLag * a - kSurLead * b;
  RearPair out{passive_left, passive_right};
  const f32 centre = (a + b) * kInvSqrt2;
  const f32 centre_term =
      weights_.centre * kCentreLeakIntoRear * (1.0f - centre_width_);
  out.left -= centre_term * centre;
  out.right += centre_term * centre;
  out.left -= weights_.left * kSurLead * a;
  out.right -= weights_.left * kSurLag * a;
  out.left += weights_.right * kSurLag * b;
  out.right += weights_.right * kSurLead * b;
  out.right -= weights_.surround_left * kSurroundIntoSurround * passive_left;
  out.left -= weights_.surround_right * kSurroundIntoSurround * passive_right;
  return out;
}

// Cancel subtracts each dominant direction's leakage from the outputs it does
// not belong in, and records what the fronts owe the renderer.
MatrixBus SteeredMatrix::Cancel(const Basis& b, const MatrixBus& passive) const {
  MatrixBus out = passive;
  const f32 centre_removed = weights_.centre * kCentreEnc * passive.centre;
  out.left -= centre_removed;
  out.right -= centre_removed;
  out.centre = centre_removed;  // owed back by the renderer
  const RearPair placed = Rears(b.left_quad, b.right_quad);
  const RearPair counterpart = Rears(b.left_in, b.right_in);
  out.surround_left = placed.left;
  out.surround_right = placed.right;
  // The whole counterpart, and the weighted part of it the steering takes out of
  // the fronts here. A surround arrives in the near channel at kSurLead and in
  // the far one at kSurLag, with opposite sign — which is why the right-hand
  // terms are negated.
  out.front_counterpart_left =
      kSurLead * counterpart.left + kSurLag * counterpart.right;
  out.front_counterpart_right =
      -(kSurLag * counterpart.left + kSurLead * counterpart.right);
  out.front_removed_left =
      kSurLead * weights_.surround_left * counterpart.left +
      kSurLag * weights_.surround_right * counterpart.right;
  out.front_removed_right =
      -(kSurLag * weights_.surround_left * counterpart.left +
        kSurLead * weights_.surround_right * counterpart.right);
  out.left -= out.front_removed_left;
  out.right -= out.front_removed_right;
  return out;
}

MatrixBus SteeredMatrix::Decode(f32 lt, f32 rt) {
  const Basis basis = Split(lt, rt);
  const MatrixBus passive = PassiveBus(basis);
  UpdateWeights(passive);
  MatrixBus bus = Cancel(basis, passive);
  // Panorama wraps front ambience into the surrounds: the front difference is
  // exactly the part of the mix that is already not centred.
  if (panorama_ > 0.0f) {
    const f32 front_side = (bus.left - bus.right) * kInvSqrt2 * panorama_;
    bus.surround_left += front_side;
    bus.surround_right -= front_side;
  }
  return bus;
}

}  // namespace audiologic
