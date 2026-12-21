// Streaming FIR convolver. Uses a double-length history ring so Process() is a
// flat, branch-free dot product that the compiler can auto-vectorise (see the
// _FIR_COPTS note in BUILD). One instance per band per channel. RT-safe.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_FIR_FILTER_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_FIR_FILTER_H_

#include <array>

#include "third_party/c/audiologic/core/dsp/fir_design.h"
#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

class FirFilter {
 public:
  // SetCoeffs installs a `taps`-length coefficient set and clears history. Non-RT.
  void SetCoeffs(const FirCoeffs& coeffs, std::size_t taps);

  // Reset zeroes the history without changing the coefficients.
  void Reset();

  // Process convolves one input sample. RT-safe.
  f32 Process(f32 x);

 private:
  FirCoeffs coeffs_{};
  std::array<f32, 2 * kMaxFirTaps> hist_{};  // double-length → branchless read
  std::size_t taps_ = kMaxFirTaps;
  std::size_t pos_ = 0;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_FIR_FILTER_H_
