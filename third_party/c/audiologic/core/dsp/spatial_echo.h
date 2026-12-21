// EchoWidenerStage — the shipped default spatial algorithm (CLAUDE.md,
// "Full-Signal Per-Band Echo with Side-Focused Injection"). Per frame:
//
//   STFT direction re-staging (stft_expand > 0; the staged field is also the
//     stage's dry reference, so wet/dry stays aligned)
//   split L and R into up to kMaxBands crossover bands
//   band-logic steering of the echo WRITE gains (the dry mix is never steered)
//   echo_c = Σ_bands Σ_taps c_band[now − tap] · tap_vol      (c = L, R)
//   e_mid  = (echo_L+echo_R)/2 · echo_mid_gain   (room colour)
//   e_side = (echo_L−echo_R)/2 · echo_side_gain  (WIDTH; negative = cross-feed)
//   wet    = {l + e_mid + e_side, r + e_mid − e_side}
//
// All state is pre-allocated in Configure; Process is RT-safe.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_ECHO_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_ECHO_H_

#include <array>
#include <cstddef>
#include <vector>

#include "third_party/c/audiologic/core/config.h"
#include "third_party/c/audiologic/core/dsp/delay_line.h"
#include "third_party/c/audiologic/core/dsp/filterbank.h"
#include "third_party/c/audiologic/core/dsp/spatial_stage.h"
#include "third_party/c/audiologic/core/dsp/steering.h"
#include "third_party/c/audiologic/core/dsp/stft_stager.h"
#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

class EchoWidenerStage : public SpatialStage {
 public:
  void Configure(const ProcessorConfig& cfg) override;
  void Reset() override;

  // Latency is the STFT re-stager's WOLA frame when it is engaged, else 0 —
  // the echo layer itself is feed-forward and adds none.
  std::size_t Latency() const override { return stft_on_ ? kStftLatency : 0; }

  SpatialFrame Process(f32 l, f32 r) override;

  std::size_t BandCount() const { return band_count_; }

  // Left/RightTapSamples expose a band's resolved integer tap delay (testing).
  std::size_t LeftTapSamples(std::size_t band, std::size_t tap) const;
  std::size_t RightTapSamples(std::size_t band, std::size_t tap) const;

 private:
  using BandBuffer = std::array<f32, kMaxBands>;
  using DelayBank = std::array<DelayLine, kMaxBands>;
  using TapTable = std::array<std::array<std::size_t, kTaps>, kMaxBands>;

  std::size_t BuildBands(const ProcessorConfig& cfg, BandEdges& edges);
  static void FillEdges(const std::vector<f32>& centers, BandEdges& edges,
                        std::size_t count);
  void ConfigureTaps(const ProcessorConfig& cfg, std::size_t count);
  f32 ChannelEcho(DelayBank& delays, const TapTable& taps, const BandBuffer& bands,
                  const BandBuffer& write_gains);

  FirFilterbank bank_l_{};
  FirFilterbank bank_r_{};
  DelayBank delay_l_{};
  DelayBank delay_r_{};
  TapTable l_tap_{};
  TapTable r_tap_{};
  std::array<f32, kTaps> tap_vol_{};   // tap_volumes * widen_scale
  BandSteering steer_{};               // band-logic dominance steering
  StftStager stft_{};                  // Tier 2 per-bin direction re-stager
  bool stft_on_ = false;

  std::size_t band_count_ = 0;
  f32 side_gain_ = 3.0f;   // echo side (width) injection gain
  f32 mid_gain_ = 0.0f;    // echo mid (room colour) injection gain
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_ECHO_H_
