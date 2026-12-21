#include "third_party/c/audiologic/core/dsp/filterbank.h"

#include <algorithm>

namespace audiologic {
namespace {

// SubtractInto computes a - b coefficient-wise into a (a band = lowpass
// difference), for the first `taps` taps.
void SubtractInto(FirCoeffs& a, const FirCoeffs& b, std::size_t taps) {
  for (std::size_t n = 0; n < taps; ++n) a[n] -= b[n];
}

constexpr f32 kNyquist = kSampleRate / 2.0f;

}  // namespace

FirCoeffs LinkwitzRileyFir::BandFir(f32 low_hz, f32 high_hz,
                                    std::size_t taps) const {
  // band = lowpass(high) - lowpass(low): the partition telescopes to a delta.
  FirCoeffs band = WindowedSincLowpass(high_hz, taps);
  SubtractInto(band, WindowedSincLowpass(low_hz, taps), taps);
  return band;
}

FirCoeffs ButterworthFir::BandFir(f32 low_hz, f32 high_hz,
                                  std::size_t taps) const {
  // Nudge the edges outward so adjacent bands overlap (~-3 dB at the nominal
  // crossover, a brighter sum) — for A/B comparison against Linkwitz-Riley.
  FirCoeffs band = WindowedSincLowpass(std::min(high_hz * 1.15f, kNyquist), taps);
  SubtractInto(band, WindowedSincLowpass(low_hz * 0.87f, taps), taps);
  return band;
}

std::unique_ptr<CrossoverStrategy> MakeCrossover(CrossoverType type) {
  if (type == CrossoverType::kButterworth) {
    return std::make_unique<ButterworthFir>();
  }
  return std::make_unique<LinkwitzRileyFir>();
}

void FirFilterbank::Configure(const CrossoverStrategy& strategy,
                              const BandEdges& edges, std::size_t count,
                              std::size_t taps) {
  count_ = std::min(count, kMaxBands);
  for (std::size_t k = 0; k < count_; ++k) {
    bands_[k].SetCoeffs(strategy.BandFir(edges[k], edges[k + 1], taps), taps);
  }
}

void FirFilterbank::Reset() {
  for (std::size_t k = 0; k < count_; ++k) bands_[k].Reset();
}

void FirFilterbank::Split(f32 x, std::array<f32, kMaxBands>& out) {
  for (std::size_t k = 0; k < count_; ++k) out[k] = bands_[k].Process(x);
}

}  // namespace audiologic
