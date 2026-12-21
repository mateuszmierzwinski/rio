#include "third_party/c/audiologic/core/dsp/band_table.h"

#include <cmath>

namespace audiologic {

f32 GeometricMean(f32 a, f32 b) { return std::sqrt(a * b); }

}  // namespace audiologic
