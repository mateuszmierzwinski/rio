#include "third_party/c/audiologic/core/dsp/limiter.h"

#include <cmath>

namespace audiologic {
namespace {

// DbToLinear converts a decibel level to a linear amplitude ratio.
f32 DbToLinear(f32 db) { return std::pow(10.0f, db / 20.0f); }

}  // namespace

void SoftClipLimiter::SetCeiling(f32 ceiling_db) {
  ceiling_ = DbToLinear(ceiling_db);
  // f(x) = x - cubic_*x^3, chosen so f is unity-slope at 0, reaches the ceiling
  // with zero slope at the saturation point, and stays monotone below it:
  //   saturation = 1.5*ceiling,  cubic = 1/(3*saturation^2).
  saturation_ = 1.5f * ceiling_;
  cubic_ = 1.0f / (3.0f * saturation_ * saturation_);
}

f32 SoftClipLimiter::Process(f32 x) const {
  if (x >= saturation_) return ceiling_;
  if (x <= -saturation_) return -ceiling_;
  return x - cubic_ * x * x * x;
}

}  // namespace audiologic
