#include "third_party/c/audiologic/core/dsp/spatial_echo.h"

#include "third_party/c/audiologic/core/dsp/band_table.h"

namespace audiologic {

void EchoWidenerStage::Configure(const ProcessorConfig& cfg) {
  BandEdges edges{};
  band_count_ = BuildBands(cfg, edges);
  const LinkwitzRileyFir strategy;
  bank_l_.Configure(strategy, edges, band_count_, kMaxFirTaps);
  bank_r_.Configure(strategy, edges, band_count_, kMaxFirTaps);
  ConfigureTaps(cfg, band_count_);
  steer_.Configure(cfg.steer_amount, cfg.steer_depth, band_count_);
  stft_on_ = cfg.stft_expand > 0.0f;
  if (stft_on_) stft_.Configure(cfg.stft_expand);
  side_gain_ = cfg.echo_side_gain;
  mid_gain_ = cfg.echo_mid_gain;
  Reset();
}

std::size_t EchoWidenerStage::BuildBands(const ProcessorConfig& cfg,
                                         BandEdges& edges) {
  std::vector<f32> centers;
  for (const BandParam& b : cfg.bands) {
    if (centers.size() >= kMaxBands) break;  // fixed-array safety (Rule 25)
    centers.push_back(b.freq_hz);
  }
  FillEdges(centers, edges, centers.size());
  return centers.size();
}

void EchoWidenerStage::FillEdges(const std::vector<f32>& centers,
                                 BandEdges& edges, std::size_t count) {
  edges[0] = 0.0f;
  for (std::size_t k = 1; k < count; ++k) {
    edges[k] = GeometricMean(centers[k - 1], centers[k]);
  }
  edges[count] = static_cast<f32>(kSampleRate) / 2.0f;
}

void EchoWidenerStage::ConfigureTaps(const ProcessorConfig& cfg,
                                     std::size_t count) {
  for (std::size_t t = 0; t < kTaps; ++t) {
    // Odd taps flip sign when alternate polarity is on (+ − + −): breaks the
    // constructive comb stack of the echo train (anti-flutter, less metallic).
    const f32 sign =
        (cfg.alternate_tap_polarity && (t % 2 == 1)) ? -1.0f : 1.0f;
    tap_vol_[t] = cfg.tap_volumes[t] * cfg.widen_scale * sign;
  }
  for (std::size_t b = 0; b < count; ++b) {
    for (std::size_t t = 0; t < kTaps; ++t) {
      l_tap_[b][t] = ClampDelaySamples(cfg.bands[b].l_base_ms * cfg.tap_multipliers[t]);
      r_tap_[b][t] = ClampDelaySamples(cfg.bands[b].r_base_ms * cfg.tap_multipliers[t]);
    }
  }
}

void EchoWidenerStage::Reset() {
  bank_l_.Reset();
  bank_r_.Reset();
  for (std::size_t b = 0; b < band_count_; ++b) {
    delay_l_[b].Reset();
    delay_r_[b].Reset();
  }
  steer_.Reset();
  stft_.Reset();
}

std::size_t EchoWidenerStage::LeftTapSamples(std::size_t band,
                                             std::size_t tap) const {
  return l_tap_[band][tap];
}

std::size_t EchoWidenerStage::RightTapSamples(std::size_t band,
                                              std::size_t tap) const {
  return r_tap_[band][tap];
}

f32 EchoWidenerStage::ChannelEcho(DelayBank& delays, const TapTable& taps,
                                  const BandBuffer& bands,
                                  const BandBuffer& write_gains) {
  f32 echo = 0.0f;
  for (std::size_t b = 0; b < band_count_; ++b) {
    delays[b].Write(bands[b] * write_gains[b]);  // band-logic steered echo send
    for (std::size_t t = 0; t < kTaps; ++t) {
      const std::size_t d = taps[b][t];
      if (d != 0) echo += delays[b].Read(d) * tap_vol_[t];  // 0-delay band = centred
    }
  }
  return echo;
}

SpatialFrame EchoWidenerStage::Process(f32 l, f32 r) {
  if (stft_on_) {  // re-staged field becomes the chain's input AND its dry
    const StereoSample staged = stft_.Process(l, r);
    l = staged.left;
    r = staged.right;
  }
  BandBuffer bl{};
  BandBuffer br{};
  bank_l_.Split(l, bl);
  bank_r_.Split(r, br);
  steer_.Update(bl, br);  // band-logic: follow each band's dominance vector
  const f32 echo_l = ChannelEcho(delay_l_, l_tap_, bl, steer_.GainsL());
  const f32 echo_r = ChannelEcho(delay_r_, r_tap_, br, steer_.GainsR());
  // Side-focused injection: the echoes' side part carries the width, the mid
  // part only adds room colour (and combs the centre), so they get independent
  // gains. A negative side gain flips the injection = cross-feed flavour.
  const f32 e_mid = 0.5f * (echo_l + echo_r) * mid_gain_;
  const f32 e_side = 0.5f * (echo_l - echo_r) * side_gain_;
  return SpatialFrame{StereoSample{l + e_mid + e_side, r + e_mid - e_side},
                      StereoSample{l, r}};
}

}  // namespace audiologic
