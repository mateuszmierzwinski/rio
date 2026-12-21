// Final output chain applied to the widened stereo signal (CLAUDE.md order):
// broadband Haas delay → 10 Hz Butterworth high-pass (DC block) → bass low-shelf
// → treble high-shelf → soft-knee ceiling limiter. The Haas ring buffer lives here (a simple inline delay line;
// the full DelayLine abstraction was removed with the FIR machinery). RT-safe.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_OUTPUT_STAGE_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_OUTPUT_STAGE_H_

#include <array>

#include "third_party/c/audiologic/core/dsp/biquad.h"
#include "third_party/c/audiologic/core/dsp/limiter.h"
#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

// The bass trim's shelf corner. 180 Hz sits above the kick and bass-guitar
// fundamentals (roughly 40-120 Hz), so the control reaches what a listener
// calls "bass", and below the low-mid body of voices and guitars (250 Hz up),
// so trimming it thins the low end rather than hollowing the music out.
inline constexpr f32 kBassShelfHz = 180.0f;

// OutputParams is the stage's settings as a named struct rather than seven
// positional arguments, so a call site reads as its own documentation (Rule 8).
struct OutputParams {
  f32 highpass_hz = 10.0f;
  f32 ceiling_db = -0.3f;
  std::size_t haas_delay = 0;  // 0 disables the Haas widener entirely
  bool haas_on_left = true;
  f32 treble_hz = 9000.0f;
  f32 treble_db = 0.0f;  // 0 bypasses the high shelf
  f32 bass_db = 0.0f;    // 0 bypasses the low shelf; negative trims the bass
};

class OutputStage {
  static_assert((kMaxHaasDelay & (kMaxHaasDelay - 1)) == 0,
                "kMaxHaasDelay must be a power of two for branchless wrap");

 public:
  // Configure sets the whole chain from `params`. A shelf whose gain is exactly
  // 0 dB is not merely flat but skipped, so a neutral tone control cannot cost
  // anything or perturb a sample. Non-RT.
  void Configure(const OutputParams& params);

  // Reset clears the high-pass, shelf and Haas state.
  void Reset();

  // Process runs Haas → high-pass → bass shelf → treble shelf → limit on one
  // stereo frame. RT-safe.
  StereoSample Process(StereoSample in);

 private:
  static constexpr std::size_t kHaasMask = kMaxHaasDelay - 1;

  StereoSample ApplyHaas(StereoSample in);
  StereoSample ApplyTone(f32 l, f32 r);

  Biquad hpf_left_{};
  Biquad hpf_right_{};
  Biquad shelf_left_{};
  Biquad shelf_right_{};
  bool shelf_on_ = false;
  Biquad bass_left_{};
  Biquad bass_right_{};
  bool bass_on_ = false;
  SoftClipLimiter limiter_{};
  std::array<f32, kMaxHaasDelay> haas_buf_{};
  std::size_t haas_pos_ = 0;
  std::size_t haas_delay_ = 0;
  bool haas_on_left_ = false;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_OUTPUT_STAGE_H_
