#include "third_party/c/audiologic/core/dsp/fir_filter.h"

namespace audiologic {

void FirFilter::SetCoeffs(const FirCoeffs& coeffs, std::size_t taps) {
  coeffs_ = coeffs;
  taps_ = taps;
  Reset();
}

void FirFilter::Reset() {
  hist_.fill(0.0f);
  pos_ = 0;
}

f32 FirFilter::Process(f32 x) {
  // Double-length ring: writing x at both pos_ and pos_+taps_ keeps the most
  // recent `taps_` samples contiguous starting at pos_, so the dot product needs
  // no wrap branch. hist_[pos_ + k] holds x[n-k].
  pos_ = (pos_ == 0) ? taps_ - 1 : pos_ - 1;
  hist_[pos_] = x;
  hist_[pos_ + taps_] = x;
  const f32* h = &hist_[pos_];
  f32 acc = 0.0f;
  for (std::size_t k = 0; k < taps_; ++k) acc += coeffs_[k] * h[k];
  return acc;
}

}  // namespace audiologic
