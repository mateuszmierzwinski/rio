// WolaEngine — the streaming weighted-overlap-add STFT front end shared by every
// frequency-domain stage (CLAUDE.md: two stages need it, so it is extracted
// rather than copied — Rule 5). It owns the analysis/synthesis windowing, the
// input history ring, the overlap-add accumulator and a radix-2 FFT with no
// external dependency; a caller supplies the per-frame spectral operation as a
// SpectrumTransform (Rule 7 — the engine depends on the interface, not on any
// particular algorithm).
//
// 1024-point frame at 75% overlap with a sqrt-Hann analysis/synthesis pair: with
// no transform applied the output is the input delayed by exactly kWolaLatency
// samples (perfect reconstruction). Adding a transform costs no extra latency.
//
// RT contract: Configure/Reset are non-RT; Process is RT-safe (all buffers are
// members, the FFT burst every kWolaHop samples is microseconds).
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_WOLA_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_WOLA_H_

#include <array>
#include <cstddef>

#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

// Frame size, hop (75% overlap), steerable bin count and the engine's latency.
inline constexpr std::size_t kWolaSize = 1024;
inline constexpr std::size_t kWolaHop = kWolaSize / 4;
inline constexpr std::size_t kWolaBins = kWolaSize / 2;  // bins 1..N/2-1 usable
inline constexpr std::size_t kWolaLatency = kWolaSize;   // ~21.3 ms at 48 kHz

// StereoSpectrum is one frame's L/R spectra (real/imaginary), the workspace a
// SpectrumTransform reads and rewrites in place. Bin i and its conjugate mirror
// kWolaSize - i must be kept conjugate-symmetric so the time signal stays real.
struct StereoSpectrum {
  std::array<f32, kWolaSize> lre{};
  std::array<f32, kWolaSize> lim{};
  std::array<f32, kWolaSize> rre{};
  std::array<f32, kWolaSize> rim{};
};

// SpectrumTransform is the per-frame spectral operation. Called on the audio
// thread once every kWolaHop samples, so implementations must be RT-safe.
class SpectrumTransform {
 public:
  virtual ~SpectrumTransform() = default;
  virtual void Apply(StereoSpectrum& spectrum) = 0;
};

class WolaEngine {
  static_assert((kWolaSize & (kWolaSize - 1)) == 0,
                "kWolaSize must be a power of two for the radix-2 FFT");

 public:
  // Configure precomputes the sqrt-Hann window and the FFT twiddles. Non-RT.
  void Configure();

  // Reset clears the signal state (window and twiddles are kept).
  void Reset();

  std::size_t Latency() const { return kWolaLatency; }

  // Process pushes one stereo sample and returns the sample from kWolaLatency
  // samples ago, with `transform` applied to every completed frame (zeros until
  // the pipeline fills). RT-safe.
  StereoSample Process(f32 l, f32 r, SpectrumTransform& transform);

  // Analyse pushes one stereo sample and runs `transform` over each completed
  // frame WITHOUT resynthesising: for a caller that wants the spectra as a
  // control signal and keeps its audio in the time domain, the inverse
  // transforms and the overlap-add would be pure waste. RT-safe.
  void Analyse(f32 l, f32 r, SpectrumTransform& transform);

 private:
  void ProcessFrame(SpectrumTransform& transform);
  void AnalyseFrame(SpectrumTransform& transform);
  void LoadFrame();
  void Synthesize();
  void Fft(std::array<f32, kWolaSize>& re, std::array<f32, kWolaSize>& im,
           bool inverse) const;

  // Streaming state: input history ring, overlap-add accumulator ring.
  std::array<f32, kWolaSize> in_l_{};
  std::array<f32, kWolaSize> in_r_{};
  std::array<f32, 2 * kWolaSize> acc_l_{};
  std::array<f32, 2 * kWolaSize> acc_r_{};
  std::size_t wpos_ = 0;
  std::size_t rpos_ = 0;
  std::size_t hop_count_ = 0;

  StereoSpectrum spec_{};

  // Precomputed at Configure (non-RT).
  std::array<f32, kWolaSize> window_{};        // sqrt-Hann
  std::array<f32, kWolaSize / 2> tw_re_{};     // FFT twiddles
  std::array<f32, kWolaSize / 2> tw_im_{};
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_WOLA_H_
