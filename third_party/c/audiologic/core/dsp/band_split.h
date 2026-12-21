// BandSplit — an eight-band splitter whose bands sum back to its input.
//
// Both remaining pieces of deep_field need to apply a slowly-varying gain per
// frequency band in the time domain: the coherence gate on the field send
// (DEEP_FIELD.md M3) and the balance guard on the field output (M5). A crossover
// with a flat power sum is not good enough for that — the neutral case has to be
// bit-exact, or the algorithm stops being a true bypass at its neutral point.
//
// The trick is the cheapest one available: a serial chain of first-order
// lowpasses, each band being what the next filter does NOT pass.
//
//     band[0] = lp(f1, x)          rest = x - band[0]
//     band[1] = lp(f2, rest)       rest = rest - band[1]
//     ...
//     band[7] = rest
//
// The bands sum to the input by construction, whatever the filters do — so
// reconstruction is exact in arithmetic and correct to a few ULP in float, rather
// than approximate in the way a crossover with a merely flat power sum is. It
// costs one one-pole per split, with no delay and no pre-ringing. Callers that
// need a BIT-exact neutral path (the coherence gate at recycle = 1) skip the
// splitter entirely rather than relying on the rounding.
//
// FEEDBACK PATH: one-pole recurrences, so this compiles strictly.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_BAND_SPLIT_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_BAND_SPLIT_H_

#include <array>
#include <cstddef>

#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

// Eight bands, seven crossovers, logarithmically spaced over the range where a
// spatial decision is meaningful: below the first edge everything is mono-ish,
// above the last there is nothing but air.
inline constexpr std::size_t kSplitBands = 8;

// BandEdgeHz returns the upper edge of band `index` (the last band is open).
f32 BandEdgeHz(std::size_t index);

// BandCentreHz returns a band's geometric centre, for mapping spectral analysis
// onto these bands.
f32 BandCentreHz(std::size_t index);

class BandSplit {
 public:
  // Configure precomputes the filter coefficients and clears state. Non-RT.
  void Configure();
  void Reset();

  // Split writes the eight band signals of `x`. Their sum is `x`, to within
  // floating-point rounding.
  void Split(f32 x, std::array<f32, kSplitBands>& bands);

  // Apply splits, scales each band by its gain and sums: an eight-band gain
  // stage. With all gains at one the result is `x` to within rounding.
  f32 Apply(f32 x, const std::array<f32, kSplitBands>& gains);

 private:
  std::array<f32, kSplitBands - 1> coefficient_{};
  std::array<f32, kSplitBands - 1> state_{};
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_BAND_SPLIT_H_
