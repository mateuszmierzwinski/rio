// Integer-sample delay line backed by a fixed power-of-two ring buffer. Each
// band owns one line into which that band's signal is written; the 4 echo taps
// read it at different offsets. The broadband Haas stage owns one more. Index
// wrap is a branchless mask, never a modulo (RT-safe).
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_DELAY_LINE_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_DELAY_LINE_H_

#include <array>

#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

class DelayLine {
  static_assert((kMaxDelayFrames & (kMaxDelayFrames - 1)) == 0,
                "kMaxDelayFrames must be a power of two for branchless wrap");

 public:
  // Write pushes one sample and advances the write head. RT-safe.
  void Write(f32 x) {
    buf_[pos_] = x;
    pos_ = (pos_ + 1) & kMask;
  }

  // Read returns the sample written `delay` samples ago (0 = just written).
  // `delay` must be < kMaxDelayFrames. Pure index math, RT-safe.
  f32 Read(std::size_t delay) const {
    return buf_[(pos_ + kMaxDelayFrames - 1 - delay) & kMask];
  }

  // Reset zeroes the buffer and rewinds the write head.
  void Reset() {
    buf_.fill(0.0f);
    pos_ = 0;
  }

 private:
  static constexpr std::size_t kMask = kMaxDelayFrames - 1;
  std::array<f32, kMaxDelayFrames> buf_{};
  std::size_t pos_ = 0;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_DELAY_LINE_H_
