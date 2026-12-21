// FIR crossover filterbank. A CrossoverStrategy computes per-band tap sets from
// band edges; FirFilterbank owns one FIR per band for a single channel and
// splits an input sample into per-band outputs. Two strategies are provided and
// selected at init (strategy pattern, CLAUDE.md): they differ only in how the
// band coefficients are computed.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_FILTERBANK_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_FILTERBANK_H_

#include <array>
#include <memory>

#include "third_party/c/audiologic/core/config.h"
#include "third_party/c/audiologic/core/dsp/fir_design.h"
#include "third_party/c/audiologic/core/dsp/fir_filter.h"
#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

// BandEdges lists count+1 ascending edge frequencies; band k spans
// [edges[k], edges[k+1]]. edges[0]=0 and edges[count]=Nyquist are implied.
using BandEdges = std::array<f32, kMaxBands + 1>;

// CrossoverStrategy computes the `taps`-length FIR for a single band's edges.
class CrossoverStrategy {
 public:
  virtual ~CrossoverStrategy() = default;
  virtual FirCoeffs BandFir(f32 low_hz, f32 high_hz, std::size_t taps) const = 0;
};

// LinkwitzRileyFir: band = lowpass(high) - lowpass(low). Bands form a partition
// of [0, Nyquist] whose sum telescopes to a pure delay, so they recombine flat.
class LinkwitzRileyFir : public CrossoverStrategy {
 public:
  FirCoeffs BandFir(f32 low_hz, f32 high_hz, std::size_t taps) const override;
};

// ButterworthFir: each band edge is nudged outward so adjacent bands overlap and
// sum with a slight peak — a brighter crossover offered for A/B comparison.
class ButterworthFir : public CrossoverStrategy {
 public:
  FirCoeffs BandFir(f32 low_hz, f32 high_hz, std::size_t taps) const override;
};

// MakeCrossover returns the strategy selected by `type` (Rule 7.2 — interface).
std::unique_ptr<CrossoverStrategy> MakeCrossover(CrossoverType type);

class FirFilterbank {
 public:
  // Configure builds one `taps`-length FIR per band from the strategy and edges.
  // Non-RT. count is clamped to kMaxBands.
  void Configure(const CrossoverStrategy& strategy, const BandEdges& edges,
                 std::size_t count, std::size_t taps = kMaxFirTaps);

  // Reset zeroes every band filter's history.
  void Reset();

  std::size_t BandCount() const { return count_; }

  // Split runs x through all bands, writing count_ outputs into out. RT-safe.
  void Split(f32 x, std::array<f32, kMaxBands>& out);

 private:
  std::array<FirFilter, kMaxBands> bands_{};
  std::size_t count_ = 0;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_FILTERBANK_H_
