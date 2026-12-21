// STFT direction re-stager — Tier 2 spatial placement (CLAUDE.md). A per-frame
// SpectrumTransform on the shared WolaEngine (wola.h) that estimates, PER
// FREQUENCY BIN, where the mix panned that bin's content (azimuth angle
// theta = atan2(|R|, |L|), centre = pi/4) and how directional it is
// (inter-channel coherence), then EXPANDS the pan angle away from centre by a
// constant-power remap: theta' = pi/4 + (theta - pi/4) * (1 + 2*expand*coh^2),
// clamped to the [0, pi/2] rails. Gains are real and positive (phase is never
// touched — no phasiness), energy-exact per bin (a = m cos, b = m sin), and
// smoothed both across time (per-bin EMA) and across neighbouring bins to
// prevent musical noise and transient smear (piano-roll benchmark).
//
// Centred content (theta = pi/4) maps to itself: the golden sound is the fixed
// point. Bass below ~150 Hz and air above ~16 kHz are never remapped. Adds
// exactly kStftLatency samples of latency; expand = 0 in the caller should
// bypass the stage entirely (zero latency).
//
// RT-safe: all buffers pre-allocated, no locks; the per-frame FFT burst (every
// 256 samples) is microseconds. Built with _IIR_COPTS (per-bin EMA recurrences).
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_STFT_STAGER_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_STFT_STAGER_H_

#include <array>
#include <cstddef>

#include "third_party/c/audiologic/core/dsp/types.h"
#include "third_party/c/audiologic/core/dsp/wola.h"

namespace audiologic {

// The stager runs on the shared WOLA frame; these names are the vocabulary the
// rest of the project (and the tests) already use for it.
inline constexpr std::size_t kStftSize = kWolaSize;
inline constexpr std::size_t kStftHop = kWolaHop;
inline constexpr std::size_t kStftBins = kWolaBins;
inline constexpr std::size_t kStftLatency = kWolaLatency;

class StftStager : public SpectrumTransform {
 public:
  // Configure sets the pan-expansion amount (0 = neutral: perfect
  // reconstruction, output = input delayed by kStftLatency), precomputes the
  // window and FFT twiddles, and clears state. Non-RT.
  void Configure(f32 expand);

  // Reset clears all signal state without touching the configuration.
  void Reset();

  // Process pushes one stereo sample and returns the processed sample from
  // kStftLatency samples ago (zeros until the pipeline fills). RT-safe.
  StereoSample Process(f32 l, f32 r);

  std::size_t Latency() const { return kStftLatency; }

  // Apply re-stages one frame's spectra in place (WolaEngine calls this).
  void Apply(StereoSpectrum& spectrum) override;

 private:
  void SteerBins(StereoSpectrum& s);
  void SteerOneBin(StereoSpectrum& s, std::size_t i);

  WolaEngine wola_{};

  // Per-bin direction state (EMA across frames) and the smoothed gains.
  std::array<f32, kStftBins> theta_{};   // smoothed pan angle
  std::array<f32, kStftBins> pl_{}, pr_{};  // smoothed powers
  std::array<f32, kStftBins> cr_{}, ci_{};  // smoothed complex cross-spectrum
  std::array<f32, kStftBins> gl_{}, gr_{};  // per-bin gains (freq-smoothed)

  f32 expand_ = 0.0f;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_STFT_STAGER_H_
