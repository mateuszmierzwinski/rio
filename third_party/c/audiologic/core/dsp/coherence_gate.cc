#include "third_party/c/audiologic/core/dsp/coherence_gate.h"

#include <cmath>

namespace audiologic {
namespace {

// The analysis range of AmbientSplit, matching the immersive algorithm's guards:
// below ~187 Hz a spatial estimate is unstable, above ~16 kHz there is only air.
constexpr std::size_t kLowBin = 4;
constexpr std::size_t kHighBin = 341;
constexpr f32 kBinHz = static_cast<f32>(kSampleRate) / kWolaSize;

// Gain slew, per sample: about 25 ms. Slow enough that the gate does not chase
// individual notes — it is answering "is this material wet?", not "is this
// moment loud?" — and fast enough to follow a section change.
constexpr f32 kSlew = 0.0008f;

// A bin quieter than this contributes nothing to its band's verdict.
constexpr f32 kBinFloor = 1e-12f;

// The ambient weight's practical ceiling on REAL audio. AmbientSplit reaches 1
// for independently drawn spectra, but successive WOLA frames overlap by 75% and
// are therefore correlated, so its estimator under-reads: fully decorrelated
// noise measures about 0.65-0.70 through this path, not 1. Normalising by that
// ceiling is what makes `recycle` mean what it says — without it, material that
// is as diffuse as material gets was still sent at 35% instead of at `recycle`.
constexpr f32 kWeightCeiling = 0.70f;

f32 Clamp01(f32 v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

}  // namespace

void CoherenceGate::Configure(f32 recycle) {
  recycle_ = recycle;
  // recycle = 1 leaves every band at unity, and the splitter reconstructs
  // exactly, so the gate is then a true pass-through rather than a near one.
  active_ = recycle < 1.0f;
  wola_.Configure();
  split_.Configure(kLowBin, kHighBin);
  split_left_.Configure();
  split_right_.Configure();
  for (std::size_t bin = 0; bin < kWolaBins; ++bin) {
    const f32 hz = bin * kBinHz;
    std::size_t band = 0;
    while (band + 1 < kSplitBands && hz > BandEdgeHz(band)) ++band;
    band_of_bin_[bin] = band;
  }
  Reset();
}

void CoherenceGate::Reset() {
  wola_.Reset();
  split_.Reset();
  split_left_.Reset();
  split_right_.Reset();
  target_.fill(1.0f);
  gain_.fill(1.0f);
}

// Apply reads the frame's ambient weights and turns them into one send gain per
// band, energy-weighted so a band's verdict comes from where its energy is.
void CoherenceGate::Apply(StereoSpectrum& spectrum) {
  split_.Update(spectrum);
  std::array<f32, kSplitBands> weighted{};
  std::array<f32, kSplitBands> energy{};
  for (std::size_t bin = kLowBin; bin < kHighBin; ++bin) {
    const f32 power = spectrum.lre[bin] * spectrum.lre[bin] +
                      spectrum.lim[bin] * spectrum.lim[bin] +
                      spectrum.rre[bin] * spectrum.rre[bin] +
                      spectrum.rim[bin] * spectrum.rim[bin];
    if (power < kBinFloor) continue;
    const std::size_t band = band_of_bin_[bin];
    weighted[band] += power * split_.Weight()[bin];
    energy[band] += power;
  }
  for (std::size_t band = 0; band < kSplitBands; ++band) {
    // A silent band keeps its gain rather than snapping to unity: nothing is
    // being sent from it anyway, and a jump would be heard when it returns.
    if (energy[band] <= 0.0f) continue;
    const f32 diffuse = Clamp01(weighted[band] / (energy[band] * kWeightCeiling));
    target_[band] = 1.0f + diffuse * (recycle_ - 1.0f);
  }
}

void CoherenceGate::Observe(f32 l, f32 r) {
  if (!active_) return;
  wola_.Analyse(l, r, *this);
}

StereoSample CoherenceGate::Shape(f32 l, f32 r) {
  if (!active_) return StereoSample{l, r};
  for (std::size_t band = 0; band < kSplitBands; ++band) {
    gain_[band] += kSlew * (target_[band] - gain_[band]);
  }
  return StereoSample{split_left_.Apply(l, gain_), split_right_.Apply(r, gain_)};
}

}  // namespace audiologic
