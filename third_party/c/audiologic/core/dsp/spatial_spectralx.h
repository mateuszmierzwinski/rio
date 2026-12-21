// SpectralXStage — twenty-band alternating Haas cross-feed
// (docs/new_features/new_audio_filter_spectralx.md).
//
// The spectrum is split into the twenty bands of a classic graphic equaliser.
// In every band except the two at the extremes, ONE channel receives a delayed
// copy of the OTHER channel's band, alternating which channel that is as
// frequency rises, with the delay running 1, 2, 4, 8, 16 ms up to the middle of
// the spectrum and back down again:
//
//   40 Hz   R <- L delayed 1 ms        1.5 kHz  R <- L delayed 16 ms
//   60 Hz   L <- R delayed 1 ms        3 kHz    L <- R delayed 16 ms
//   170 Hz  R <- L delayed 2 ms        4.5 kHz  R <- L delayed 8 ms   ... and down
//
// A delayed copy of the opposite channel inside the Haas fusion zone is heard as
// direction rather than as an echo, and alternating the direction band by band
// spreads the spectrum across the field instead of pushing the whole image one
// way. `spatial_mix` crossfades each band between its own channel and the
// delayed opposite one, so 0 is a true bypass and the stage adds no latency at
// all in that state.
//
// TWO PROPERTIES OF THIS DESIGN ARE WORTH KNOWING BEFORE TUNING IT:
//
//   * It combs on mono fold-down, unavoidably. Summing L+R adds a signal to a
//     delayed copy of itself, one notch pattern per band (1 ms puts the first
//     notch at 500 Hz; 16 ms puts them 31 Hz apart). This is inherent to
//     cross-feed, not a defect in the implementation, and it is the price the
//     approach charges for its width. `MonoSumResponse` in the tests measures
//     it rather than pretending it is not there.
//   * Its longest delays sit on 1.5 kHz and 3 kHz — the vocal presence band,
//     which the echo widener's own table deliberately notches after an earlier
//     revision made centred voices sound mechanical. The table here is built as
//     specified so it can be judged on measurement; see WHITEPAPER.md §9.
//
// All state is pre-allocated in Configure; Process is RT-safe.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_SPECTRALX_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_SPECTRALX_H_

#include <array>
#include <cstddef>

#include "third_party/c/audiologic/core/config.h"
#include "third_party/c/audiologic/core/dsp/delay_line.h"
#include "third_party/c/audiologic/core/dsp/filterbank.h"
#include "third_party/c/audiologic/core/dsp/spatial_stage.h"
#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

// One row of the cross-feed table: the band's centre frequency, the delay its
// copy is heard at, and which channel receives that copy.
struct SpectralXBand {
  f32 freq_hz;
  f32 delay_ms;
  bool to_right;
};

// The table, exactly as specified. The two extreme bands carry no delay and are
// passed through: 20 Hz is below where an interaural time difference means
// anything, and 20 Hz of width would only move the sub-bass around the room.
inline constexpr std::size_t kSpectralXBands = 20;
inline constexpr SpectralXBand kSpectralXTable[kSpectralXBands] = {
    {20.0f, 0.0f, false},    {40.0f, 1.0f, true},     {60.0f, 1.0f, false},
    {170.0f, 2.0f, true},    {310.0f, 2.0f, false},   {440.0f, 4.0f, true},
    {600.0f, 4.0f, false},   {800.0f, 8.0f, true},    {1000.0f, 8.0f, false},
    {1500.0f, 16.0f, true},  {3000.0f, 16.0f, false}, {4500.0f, 8.0f, true},
    {6000.0f, 8.0f, false},  {8000.0f, 4.0f, true},   {10000.0f, 4.0f, false},
    {12000.0f, 2.0f, true},  {14000.0f, 2.0f, false}, {16000.0f, 1.0f, true},
    {18000.0f, 1.0f, false}, {20000.0f, 0.0f, false},
};

class SpectralXStage : public SpatialStage {
 public:
  void Configure(const ProcessorConfig& cfg) override;
  void Reset() override;

  // The crossover is linear-phase, so an engaged stage delays everything by the
  // filterbank's group delay — including its own dry reference, which is why
  // that is delayed too rather than taken live. At mix 0 the bank is bypassed
  // entirely and the stage costs nothing and delays nothing.
  std::size_t Latency() const override { return active_ ? kFirGroupDelay : 0; }

  SpatialFrame Process(f32 l, f32 r) override;

  // The resolved integer delay of a band, and which channel receives its copy.
  // Exposed for the tests: a table that silently rounds to the wrong sample
  // count is the defect a frequency-domain measurement would never localise.
  std::size_t DelaySamples(std::size_t band) const;
  static bool TargetsRight(std::size_t band) { return kSpectralXTable[band].to_right; }

 private:
  using BandBuffer = std::array<f32, kMaxBands>;

  void BuildEdges(BandEdges& edges) const;
  f32 CrossFeed(std::size_t band, f32 own, f32 other_delayed) const;

  FirFilterbank bank_l_{};
  FirFilterbank bank_r_{};
  std::array<DelayLine, kSpectralXBands> delay_l_{};
  std::array<DelayLine, kSpectralXBands> delay_r_{};
  std::array<std::size_t, kSpectralXBands> delay_samples_{};
  // The dry reference, held on the same delay the crossover imposes so the
  // Processor's wet/dry blend stays sample-aligned.
  DelayLine dry_l_{};
  DelayLine dry_r_{};
  f32 mix_ = 0.0f;
  bool active_ = false;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_SPECTRALX_H_
