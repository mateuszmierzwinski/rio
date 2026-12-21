#include "third_party/c/audiologic/core/dsp/spatial_spectralx.h"

#include "third_party/c/audiologic/core/dsp/band_table.h"

namespace audiologic {

void SpectralXStage::Configure(const ProcessorConfig& cfg) {
  mix_ = cfg.spatial_mix;
  // Zero is a true bypass rather than a crossfade that happens to land on the
  // input: an engaged filterbank still costs 20 FIRs per channel and still
  // delays the signal, and neither is acceptable for a knob at rest.
  active_ = mix_ > 0.0f;
  BandEdges edges{};
  BuildEdges(edges);
  const LinkwitzRileyFir strategy;
  bank_l_.Configure(strategy, edges, kSpectralXBands, kMaxFirTaps);
  bank_r_.Configure(strategy, edges, kSpectralXBands, kMaxFirTaps);
  for (std::size_t b = 0; b < kSpectralXBands; ++b) {
    delay_samples_[b] = ClampDelaySamples(kSpectralXTable[b].delay_ms);
  }
  Reset();
}

// BuildEdges puts a crossover at the geometric mean of neighbouring centres.
// The table lists CENTRE frequencies (it is a graphic equaliser's band list), so
// treating them as edges would shift every band up by half its width and put the
// 16 ms delay somewhere other than where it was asked for.
void SpectralXStage::BuildEdges(BandEdges& edges) const {
  edges[0] = 0.0f;
  for (std::size_t b = 1; b < kSpectralXBands; ++b) {
    edges[b] = GeometricMean(kSpectralXTable[b - 1].freq_hz, kSpectralXTable[b].freq_hz);
  }
  edges[kSpectralXBands] = static_cast<f32>(kSampleRate) / 2.0f;
}

void SpectralXStage::Reset() {
  bank_l_.Reset();
  bank_r_.Reset();
  for (std::size_t b = 0; b < kSpectralXBands; ++b) {
    delay_l_[b].Reset();
    delay_r_[b].Reset();
  }
  dry_l_.Reset();
  dry_r_.Reset();
}

std::size_t SpectralXStage::DelaySamples(std::size_t band) const {
  return band < kSpectralXBands ? delay_samples_[band] : 0;
}

// CrossFeed is the mix itself: a crossfade, not an addition. Adding the copy
// would raise the level of every band that receives one, so turning the knob up
// would read as "louder" before it read as "wider" — and the two are exactly
// what a listener confuses.
f32 SpectralXStage::CrossFeed(std::size_t band, f32 own, f32 other_delayed) const {
  if (delay_samples_[band] == 0) return own;  // the 20 Hz and 20 kHz rows
  return (1.0f - mix_) * own + mix_ * other_delayed;
}

SpatialFrame SpectralXStage::Process(f32 l, f32 r) {
  if (!active_) return SpatialFrame{StereoSample{l, r}, StereoSample{l, r}};
  dry_l_.Write(l);
  dry_r_.Write(r);
  BandBuffer bl{};
  BandBuffer br{};
  bank_l_.Split(l, bl);
  bank_r_.Split(r, br);
  f32 wet_l = 0.0f;
  f32 wet_r = 0.0f;
  for (std::size_t b = 0; b < kSpectralXBands; ++b) {
    delay_l_[b].Write(bl[b]);
    delay_r_[b].Write(br[b]);
    const std::size_t d = delay_samples_[b];
    // Only the receiving channel is touched; the other keeps its own band
    // whole, which is what makes the alternation a spread rather than a swap.
    if (kSpectralXTable[b].to_right) {
      wet_l += bl[b];
      wet_r += CrossFeed(b, br[b], delay_l_[b].Read(d));
    } else {
      wet_l += CrossFeed(b, bl[b], delay_r_[b].Read(d));
      wet_r += br[b];
    }
  }
  return SpatialFrame{StereoSample{wet_l, wet_r},
                      StereoSample{dry_l_.Read(kFirGroupDelay),
                                   dry_r_.Read(kFirGroupDelay)}};
}

}  // namespace audiologic
