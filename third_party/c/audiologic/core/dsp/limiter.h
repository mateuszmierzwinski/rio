// Cubic soft-knee ceiling limiter. Protects against inter-sample peaks by
// holding the output below a -0.3 dBFS ceiling. Small signals pass at unity
// gain; as the level approaches the ceiling a 3rd-order polynomial rounds the
// transition (no hard corner → no audible click), and the output is provably
// bounded by the ceiling and monotonic. RT-safe (a few multiplies per sample).
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_LIMITER_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_LIMITER_H_

#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

class SoftClipLimiter {
 public:
  // SetCeiling sets the output ceiling in dBFS (e.g. -0.3) and derives the
  // cubic knee. Non-RT.
  void SetCeiling(f32 ceiling_db);

  // Ceiling returns the linear ceiling amplitude.
  f32 Ceiling() const { return ceiling_; }

  // Process soft-clips one sample; the result is always within [-ceiling,
  // ceiling]. RT-safe.
  f32 Process(f32 x) const;

 private:
  f32 ceiling_ = 1.0f;   // linear ceiling amplitude
  f32 saturation_ = 1.0f;   // input magnitude at which the ceiling is reached
  f32 cubic_ = 0.0f;   // coefficient of the -x^3 knee term
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_LIMITER_H_
