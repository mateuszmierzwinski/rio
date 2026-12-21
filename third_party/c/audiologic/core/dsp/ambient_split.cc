#include "third_party/c/audiologic/core/dsp/ambient_split.h"

#include <cmath>

namespace audiologic {
namespace {

// Per-frame EMA on the covariance (hop = 5.3 ms): ~16 effective frames, so the
// estimate integrates over ~85 ms. Slower than the direction estimator in
// stft_stager because a rank-2 estimate needs more evidence than a pan angle
// does — too fast and every bin reads as purely coherent (see the header).
constexpr f32 kCovEma = 0.12f;
// EMA BIAS CORRECTION. For truly independent channels the cross-spectrum should
// average to zero, but a finite average leaves E|C|^2 = a/(2-a) * Pl * Pr, which
// reads as coherence that is not there — diffuse content would be classified as
// a source and never re-placed at all. Subtracting that expectation makes the
// estimator unbiased at both ends: independent channels resolve to w = 1, a
// coherent source to w ~ 0.03 (the residual is far below the smoothing floor).
constexpr f32 kCrossBias = kCovEma / (2.0f - kCovEma);
// Weight floor: below this the bin is treated as a pure source. It absorbs the
// bias correction's residual (a coherent bin lands at ~0.033) so coherent content
// resolves to exactly 0 and is left bit-exactly alone. The remaining range is
// rescaled, so a fully diffuse bin still reaches 1. Kept just above the residual
// rather than comfortably above it: a wider floor also discards the weak but real
// diffuseness that most mastered music has, which is exactly the content this
// algorithm exists to re-place.
constexpr f32 kWeightFloor = 0.05f;
constexpr f32 kEps = 1e-12f;
// Bins quieter than this are silence or crossover leakage: their covariance is
// numerically meaningless, so they resolve to "all primary" (a no-op).
constexpr f32 kSilenceFloor = 1e-9f;

f32 Clamp01(f32 v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

f32 Clamp(f32 lo, f32 hi, f32 v) { return v < lo ? lo : (v > hi ? hi : v); }

}  // namespace

void AmbientSplit::Configure(std::size_t low_bin, std::size_t high_bin) {
  low_bin_ = low_bin;
  high_bin_ = high_bin < kWolaBins ? high_bin : kWolaBins;
  Reset();
}

void AmbientSplit::Reset() {
  pl_.fill(0.0f);
  pr_.fill(0.0f);
  cr_.fill(0.0f);
  ci_.fill(0.0f);
  raw_.fill(0.0f);
  w_.fill(0.0f);
  headroom_.fill(0.0f);
  smooth_headroom_.fill(0.0f);
  smooth_w_.fill(0.0f);
  raw_cross_r_.fill(0.0f);
  raw_cross_i_.fill(0.0f);
  cross_r_.fill(0.0f);
  cross_i_.fill(0.0f);
}

void AmbientSplit::Update(const StereoSpectrum& spectrum) {
  for (std::size_t i = low_bin_; i < high_bin_; ++i) UpdateOneBin(spectrum, i);
  SmoothAcrossBins();
}

void AmbientSplit::UpdateOneBin(const StereoSpectrum& s, std::size_t i) {
  const f32 a2 = s.lre[i] * s.lre[i] + s.lim[i] * s.lim[i];
  const f32 b2 = s.rre[i] * s.rre[i] + s.rim[i] * s.rim[i];
  pl_[i] += kCovEma * (a2 - pl_[i]);
  pr_[i] += kCovEma * (b2 - pr_[i]);
  cr_[i] += kCovEma * ((s.lre[i] * s.rre[i] + s.lim[i] * s.rim[i]) - cr_[i]);
  ci_[i] += kCovEma * ((s.lim[i] * s.rre[i] - s.lre[i] * s.rim[i]) - ci_[i]);
  const f32 sum = pl_[i] + pr_[i];
  if (sum < kSilenceFloor) {  // nothing here: all primary, no rendering
    raw_[i] = 0.0f;
    headroom_[i] = 0.0f;
    return;
  }
  // Mid and side power follow from the covariance: M = (Pl+Pr+2ReC)/4 and
  // S = (Pl+Pr-2ReC)/4, so (M-S)/(M+S) is just 2*ReC/(Pl+Pr).
  // Mid and side power follow from the covariance: M = (Pl+Pr+2ReC)/4 and
  // S = (Pl+Pr-2ReC)/4, so (M-S)/(M+S) is 2*ReC/(Pl+Pr). The cross terms are
  // normalised by the same (M+S) so a renderer can steer with them directly.
  headroom_[i] = Clamp01(2.0f * cr_[i] / sum);
  raw_cross_r_[i] = Clamp(-1.0f, 1.0f, (pl_[i] - pr_[i]) / sum);
  raw_cross_i_[i] = Clamp(-1.0f, 1.0f, -2.0f * ci_[i] / sum);
  const f32 d = pl_[i] - pr_[i];
  const f32 biased = cr_[i] * cr_[i] + ci_[i] * ci_[i];
  const f32 floor = kCrossBias * pl_[i] * pr_[i];
  const f32 c2 = biased > floor ? biased - floor : 0.0f;
  const f32 lambda_minus = 0.5f * (sum - std::sqrt(d * d + 4.0f * c2));
  const f32 diffuse = lambda_minus > 0.0f ? lambda_minus : 0.0f;
  raw_[i] = Clamp01(2.0f * diffuse / (sum + kEps));
}

// Every per-bin control signal ends up modulating an angle, and an angle that
// jitters from bin to bin is a fast-varying phase — an echo in disguise. These are
// descriptions of broad spatial structure, not of spectral detail, so they are
// smoothed over +/- kSmoothBins (about 375 Hz, the order of a critical band at
// 2-4 kHz) rather than the three bins used for the extraction gains. Measured: a
// three-tap smoother left 105 samples of group delay in the rendered phase, over
// twice the sub-millisecond bound; this brings it back inside.
constexpr int kSmoothBins = 8;

// SmoothWide is a symmetric box average, edge-clamped.
void SmoothWide(const AmbientSplit::BinArray& in, AmbientSplit::BinArray& out,
                std::size_t low, std::size_t high) {
  if (high <= low) return;
  for (std::size_t i = low; i < high; ++i) {
    f32 sum = 0.0f;
    int used = 0;
    for (int d = -kSmoothBins; d <= kSmoothBins; ++d) {
      const long k = static_cast<long>(i) + d;
      const std::size_t clamped = k < static_cast<long>(low)
                                      ? low
                                      : (k >= static_cast<long>(high) ? high - 1
                                                                      : static_cast<std::size_t>(k));
      sum += in[clamped];
      ++used;
    }
    out[i] = sum / static_cast<f32>(used);
  }
}

void AmbientSplit::SmoothAcrossBins() {
  // Three-tap smoothing of the weight across frequency: the same
  // anti-musical-noise doctrine the direction stager uses. Reading from raw_
  // and writing to w_ keeps the filter non-recursive across bins.
  for (std::size_t i = low_bin_; i < high_bin_; ++i) {
    const f32 prev = i > low_bin_ ? raw_[i - 1] : raw_[i];
    const f32 next = (i + 1 < high_bin_) ? raw_[i + 1] : raw_[i];
    const f32 mean = (prev + raw_[i] + next) / 3.0f;
    w_[i] = mean <= kWeightFloor
                ? 0.0f
                : Clamp01((mean - kWeightFloor) / (1.0f - kWeightFloor));
  }
  SmoothWide(raw_cross_r_, cross_r_, low_bin_, high_bin_);
  SmoothWide(raw_cross_i_, cross_i_, low_bin_, high_bin_);
  SmoothWide(headroom_, smooth_headroom_, low_bin_, high_bin_);
  SmoothWide(w_, smooth_w_, low_bin_, high_bin_);
}

}  // namespace audiologic
