// Windowed-sinc FIR coefficient design (Blackman window, linear phase). Used to
// build the crossover filterbank's per-band bandpass filters at init. Pure
// functions, no state, non-RT.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_FIR_DESIGN_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_FIR_DESIGN_H_

#include <array>

#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

// FirCoeffs is a fixed-capacity coefficient array; only the first `taps` entries
// are meaningful for a given filter.
using FirCoeffs = std::array<f32, kMaxFirTaps>;

// WindowedSincLowpass returns a `taps`-length linear-phase low-pass at cutoff_hz
// with unity DC gain. cutoff <= 0 yields all-zeros; cutoff >= Nyquist yields a
// pure delta (all-pass).
FirCoeffs WindowedSincLowpass(f32 cutoff_hz, std::size_t taps = kMaxFirTaps);

// WindowedSincHighpass returns the complementary high-pass (delta − lowpass), so
// lowpass(f) + highpass(f) is exactly a delta.
FirCoeffs WindowedSincHighpass(f32 cutoff_hz, std::size_t taps = kMaxFirTaps);

// DeltaFir returns a unit impulse at the centre tap (identity / pure delay).
FirCoeffs DeltaFir(std::size_t taps = kMaxFirTaps);

// DbToLinear converts a decibel level to a linear amplitude ratio.
f32 DbToLinear(f32 db);

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_FIR_DESIGN_H_
