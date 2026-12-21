// Band-edge helper. Band split points are placed at the geometric mean of
// adjacent band centre frequencies (perceptually the midpoint on a log axis).
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_BAND_TABLE_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_BAND_TABLE_H_

#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

// GeometricMean returns sqrt(a*b) — the log-scale midpoint of two frequencies.
f32 GeometricMean(f32 a, f32 b);

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_BAND_TABLE_H_
