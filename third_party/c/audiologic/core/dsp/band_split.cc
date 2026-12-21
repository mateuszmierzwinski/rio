#include "third_party/c/audiologic/core/dsp/band_split.h"

#include <cmath>

namespace audiologic {
namespace {

// Seven crossover frequencies, roughly logarithmic.
constexpr std::array<f32, kSplitBands - 1> kEdgeHz{120.0f,  300.0f,  700.0f,
                                                   1500.0f, 3000.0f, 6000.0f,
                                                   10000.0f};
constexpr f32 kTwoPi = 6.28318530717958647692f;

}  // namespace

f32 BandEdgeHz(std::size_t index) {
  return index < kEdgeHz.size() ? kEdgeHz[index] : 0.5f * kSampleRate;
}

f32 BandCentreHz(std::size_t index) {
  const f32 low = index == 0 ? 40.0f : kEdgeHz[index - 1];
  const f32 high = BandEdgeHz(index);
  return std::sqrt(low * high);
}

void BandSplit::Configure() {
  for (std::size_t i = 0; i < coefficient_.size(); ++i) {
    coefficient_[i] = 1.0f - std::exp(-kTwoPi * kEdgeHz[i] / kSampleRate);
  }
  Reset();
}

void BandSplit::Reset() { state_.fill(0.0f); }

void BandSplit::Split(f32 x, std::array<f32, kSplitBands>& bands) {
  f32 rest = x;
  for (std::size_t i = 0; i < coefficient_.size(); ++i) {
    state_[i] += coefficient_[i] * (rest - state_[i]);
    bands[i] = state_[i];
    rest -= state_[i];
  }
  bands[kSplitBands - 1] = rest;
}

f32 BandSplit::Apply(f32 x, const std::array<f32, kSplitBands>& gains) {
  std::array<f32, kSplitBands> bands{};
  Split(x, bands);
  f32 sum = 0.0f;
  for (std::size_t i = 0; i < kSplitBands; ++i) sum += gains[i] * bands[i];
  return sum;
}

}  // namespace audiologic
