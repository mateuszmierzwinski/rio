// Fundamental DSP types and compile-time constants shared across the audiologic
// core. Pure header — no I/O, no PipeWire, no allocation. Every value here is a
// compile-time constant so the audio callback never allocates (see the audio
// callback constraints in CLAUDE.md).
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_TYPES_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_TYPES_H_

#include <cstddef>
#include <cstdint>

namespace audiologic {

using f32 = float;
using f64 = double;

// StereoSample is a single L/R frame. Pure data carrier passed by value through
// the RT pipeline.
struct StereoSample {
  f32 left = 0.0f;
  f32 right = 0.0f;
};

// Internal processing sample rate. All DSP runs at this rate; the resampler port
// brings foreign rates here before processing (CLAUDE.md — upsample to 48 kHz).
inline constexpr int kSampleRate = 48000;

// Maximum FIR length for the crossover filterbank. Coefficient arrays are
// pre-allocated to this size; 256 taps at 48 kHz gives ~2.66 ms group delay,
// uniform across all bands (linear phase).
inline constexpr std::size_t kMaxFirTaps = 256;

// GroupDelay returns the linear-phase group delay (center-tap index) of a
// `taps`-length FIR, in samples.
inline constexpr std::size_t GroupDelay(std::size_t taps) { return (taps - 1) / 2; }

// Group delay at the maximum tap count — the default/full-quality latency.
inline constexpr std::size_t kFirGroupDelay = GroupDelay(kMaxFirTaps);

// Number of echo taps per band (CLAUDE.md — geometric decay 0.5/0.25/0.125/
// 0.0625; a 5th tap at -30 dB is inaudible, so 4 is the perceptual ceiling).
inline constexpr std::size_t kTaps = 4;

// Delay-line ring capacity, shared by the per-band echo lines (L and R) and the
// broadband Haas line. Power of two so the index wrap is a branchless mask. The
// largest echo tap is 24 ms (1152 samples), the Haas line reaches 25 ms (1200);
// 2048 covers both.
inline constexpr std::size_t kMaxDelayFrames = 2048;

// The broadband Haas line uses the same ring capacity as the echo lines.
inline constexpr std::size_t kMaxHaasDelay = kMaxDelayFrames;

// Upper bound on the number of frequency bands. The default table yields 15; 32
// leaves headroom for retuned tables and keeps every band buffer a fixed,
// pre-allocated array (no RT allocation).
inline constexpr std::size_t kMaxBands = 32;

// Channels processed with the full widening pipeline (the canonical L/R pair).
// Channels 2..N are passed through unmodified.
inline constexpr std::size_t kStereo = 2;

// Samples per millisecond at kSampleRate; used for ms→sample conversion.
inline constexpr f32 kSamplesPerMs = kSampleRate / 1000.0f;

// MsToSamples converts a delay in milliseconds to an integer sample count,
// rounded to the nearest sample (CLAUDE.md — fractional delay is quantised, the
// sub-sample error is inaudible at 48 kHz).
inline int MsToSamples(f32 ms) {
  return static_cast<int>(ms * kSamplesPerMs + 0.5f);
}

// ClampDelaySamples converts a millisecond delay to a ring-buffer read offset,
// clamped to the line capacity so an out-of-range config can never read past
// the buffer (Rule 25 — the config file is untrusted input).
inline std::size_t ClampDelaySamples(f32 ms) {
  const int n = MsToSamples(ms);
  const std::size_t s = n > 0 ? static_cast<std::size_t>(n) : 0;
  return s < kMaxDelayFrames ? s : kMaxDelayFrames - 1;
}

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_TYPES_H_
