#include "third_party/c/audiologic/core/dsp/portable_math.h"

#include <cmath>

namespace audiologic {

f32 Atan2(f32 y, f32 x) {
  return static_cast<f32>(std::atan2(static_cast<double>(y),
                                     static_cast<double>(x)));
}

f32 Log10(f32 v) {
  return static_cast<f32>(std::log10(static_cast<double>(v)));
}

f32 Db(f32 ratio) { return 20.0f * Log10(ratio); }

}  // namespace audiologic
