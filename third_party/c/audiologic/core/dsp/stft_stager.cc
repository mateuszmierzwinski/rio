#include "third_party/c/audiologic/core/dsp/stft_stager.h"

#include <cmath>

#include "third_party/c/audiologic/core/dsp/portable_math.h"

namespace audiologic {
namespace {

constexpr f32 kPi = 3.14159265358979323846f;
constexpr f32 kQuarterPi = kPi / 4.0f;
constexpr f32 kHalfPi = kPi / 2.0f;
constexpr f32 kEps = 1e-12f;
// Per-frame EMA (hop = 5.3 ms): direction estimates settle in ~5 frames.
constexpr f32 kFrameEma = 0.3f;
// Steered bin range: leave bass (< ~150 Hz — unstable estimates, mono compat)
// and air (> ~16 kHz) untouched. Bin width = 48000/1024 = 46.875 Hz.
constexpr std::size_t kLowBin = 4;     // ~187 Hz
constexpr std::size_t kHighBin = 341;  // ~16 kHz
constexpr f32 kMaxBinGain = 4.0f;

f32 Clamp(f32 v, f32 lo, f32 hi) { return v < lo ? lo : (v > hi ? hi : v); }

}  // namespace

void StftStager::Configure(f32 expand) {
  expand_ = expand;
  wola_.Configure();
  Reset();
}

void StftStager::Reset() {
  wola_.Reset();
  theta_.fill(kQuarterPi);
  pl_.fill(0.0f);
  pr_.fill(0.0f);
  cr_.fill(0.0f);
  ci_.fill(0.0f);
  gl_.fill(1.0f);
  gr_.fill(1.0f);
}

StereoSample StftStager::Process(f32 l, f32 r) {
  return wola_.Process(l, r, *this);
}

void StftStager::Apply(StereoSpectrum& spectrum) { SteerBins(spectrum); }

void StftStager::SteerBins(StereoSpectrum& s) {
  for (std::size_t i = kLowBin; i < kHighBin; ++i) SteerOneBin(s, i);
  // Smooth gains across neighbouring bins (kills musical noise), then apply to
  // bin i and its conjugate mirror so the time signal stays real.
  f32 prev_l = 1.0f, prev_r = 1.0f;
  for (std::size_t i = kLowBin; i < kHighBin; ++i) {
    const f32 next_l = (i + 1 < kHighBin) ? gl_[i + 1] : 1.0f;
    const f32 next_r = (i + 1 < kHighBin) ? gr_[i + 1] : 1.0f;
    const f32 sl = (prev_l + gl_[i] + next_l) / 3.0f;
    const f32 sr = (prev_r + gr_[i] + next_r) / 3.0f;
    prev_l = gl_[i];
    prev_r = gr_[i];
    const std::size_t m = kStftSize - i;  // conjugate mirror bin
    s.lre[i] *= sl; s.lim[i] *= sl; s.lre[m] *= sl; s.lim[m] *= sl;
    s.rre[i] *= sr; s.rim[i] *= sr; s.rre[m] *= sr; s.rim[m] *= sr;
  }
}

void StftStager::SteerOneBin(StereoSpectrum& s, std::size_t i) {
  const f32 a = std::sqrt(s.lre[i] * s.lre[i] + s.lim[i] * s.lim[i]);
  const f32 b = std::sqrt(s.rre[i] * s.rre[i] + s.rim[i] * s.rim[i]);
  // Smooth the direction estimators across frames. A silent bin keeps its last
  // angle (atan2 of noise would drag theta toward a rail); its coherence decays
  // to 0, which gates the expansion off anyway.
  if (a + b > 1e-6f) {
    theta_[i] += kFrameEma * (Atan2(b, a + kEps) - theta_[i]);
  }
  pl_[i] += kFrameEma * (a * a - pl_[i]);
  pr_[i] += kFrameEma * (b * b - pr_[i]);
  cr_[i] += kFrameEma * ((s.lre[i] * s.rre[i] + s.lim[i] * s.rim[i]) - cr_[i]);
  ci_[i] += kFrameEma * ((s.lim[i] * s.rre[i] - s.lre[i] * s.rim[i]) - ci_[i]);
  // Coherence gates the expansion: only phase-coherent (directional) content is
  // re-staged; reverb/ambience keeps its natural placement.
  const f32 coh = std::sqrt(cr_[i] * cr_[i] + ci_[i] * ci_[i]) /
                  (std::sqrt(pl_[i] * pr_[i]) + kEps);
  const f32 eff = expand_ * Clamp(coh, 0.0f, 1.0f) * Clamp(coh, 0.0f, 1.0f);
  const f32 target =
      Clamp(kQuarterPi + (theta_[i] - kQuarterPi) * (1.0f + 2.0f * eff),
            0.0f, kHalfPi);
  // Constant-power re-pan: a = m cos(theta), b = m sin(theta) exactly, so these
  // real gains move the bin to theta' with bin energy m^2 preserved.
  gl_[i] = Clamp(std::cos(target) / (std::cos(theta_[i]) + kEps), 0.0f, kMaxBinGain);
  gr_[i] = Clamp(std::sin(target) / (std::sin(theta_[i]) + kEps), 0.0f, kMaxBinGain);
}

}  // namespace audiologic
