#include "third_party/c/audiologic/core/dsp/steering.h"

#include <cmath>

namespace audiologic {
namespace {

constexpr f32 kEmaAlpha = 0.0007f;  // ~30 ms energy integration at 48 kHz
constexpr f32 kGainSlew = 0.002f;   // ~10 ms gain slew (no zipper noise)
constexpr int kCtrlPeriod = 64;     // target refresh every 64 samples (1.3 ms)
constexpr f32 kEps = 1e-9f;
// Division guard for the correlation estimate. Must be far below the energies
// the silence floor lets through, or it biases rho below 1 on weak-but-real
// correlated bands and "steers" perfectly centred content (audible at high
// echo_side_gain as a false depth push).
constexpr f32 kRhoEps = 1e-12f;
// Bands below this total energy (~ -60 dBFS) are crossover leakage/silence:
// steering them is inaudible at best and, worse, their correlation estimate is
// numerically meaningless — so they steer to neutral.
constexpr f32 kSilenceFloor = 1e-6f;
// Combined gain cap: pan contrast x depth may not exceed +6 dB / -12 dB, so
// steering can never pump a band into the limiter or mute it outright.
constexpr f32 kMinGain = 0.25f;
constexpr f32 kMaxGain = 2.0f;

f32 Clamp(f32 v, f32 lo, f32 hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Contrast redistributes an energy ratio toward the dominant side:
// rl' = rl^g / (rl^g + (1-rl)^g). g = 1 is identity, g > 1 exaggerates.
f32 Contrast(f32 rl, f32 g) {
  const f32 a = std::exp(g * std::log(rl));
  const f32 b = std::exp(g * std::log(1.0f - rl));
  return a / (a + b);
}

}  // namespace

void BandSteering::Configure(f32 amount, f32 depth, std::size_t count) {
  gamma_ = 1.0f + 3.0f * amount;  // amount 0..1 -> contrast exponent 1..4
  depth_ = depth;
  count_ = count;
  active_ = amount > 0.0f || depth > 0.0f;
  Reset();
}

void BandSteering::Reset() {
  el_.fill(0.0f);
  er_.fill(0.0f);
  ec_.fill(0.0f);
  gl_.fill(1.0f);
  gr_.fill(1.0f);
  tl_.fill(1.0f);
  tr_.fill(1.0f);
  countdown_ = 0;
}

void BandSteering::Update(const BandBuffer& bl, const BandBuffer& br) {
  if (!active_) return;
  for (std::size_t k = 0; k < count_; ++k) {
    el_[k] += kEmaAlpha * (bl[k] * bl[k] - el_[k]);
    er_[k] += kEmaAlpha * (br[k] * br[k] - er_[k]);
    ec_[k] += kEmaAlpha * (bl[k] * br[k] - ec_[k]);
  }
  if (--countdown_ <= 0) {
    countdown_ = kCtrlPeriod;
    RefreshTargets();
  }
  for (std::size_t k = 0; k < count_; ++k) {
    gl_[k] += kGainSlew * (tl_[k] - gl_[k]);
    gr_[k] += kGainSlew * (tr_[k] - gr_[k]);
  }
}

void BandSteering::RefreshTargets() {
  for (std::size_t k = 0; k < count_; ++k) {
    const f32 total = el_[k] + er_[k];
    if (total < kSilenceFloor) {  // silence/leakage: steer to neutral
      tl_[k] = 1.0f;
      tr_[k] = 1.0f;
      continue;
    }
    const f32 rl = Clamp(el_[k] / total, 0.001f, 0.999f);
    const f32 rls = Contrast(rl, gamma_);
    // Correlation ~1 = centred (anchored); ~0/neg = ambience (pushed deeper).
    const f32 rho = ec_[k] / (std::sqrt(el_[k] * er_[k]) + kRhoEps);
    const f32 depth = 1.0f + depth_ * (1.0f - Clamp(rho, 0.0f, 1.0f));
    tl_[k] = Clamp(std::sqrt(rls / rl) * depth, kMinGain, kMaxGain);
    tr_[k] = Clamp(std::sqrt((1.0f - rls) / (1.0f - rl)) * depth, kMinGain, kMaxGain);
  }
}

}  // namespace audiologic
