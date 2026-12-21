// Per-band dominance steering — "band logic", a Pro Logic-style active matrix
// at 15-band resolution (CLAUDE.md). For each crossover band it continuously
// estimates the dominance vector from smoothed energies: the L/R axis (which
// side the band's content is panned to) and the C/S axis (inter-channel
// correlation: ~1 = centred/correlated, ~0/neg = decorrelated ambience). It
// then steers the band's ECHO WRITE GAINS — never the dry signal — so the
// added space follows the mix's own placement: panned content gets its echoes
// pushed harder toward its side (separation contrast), decorrelated content
// gets deeper echoes (pushed back). Centred, correlated content steers to
// unity gains — the untouched golden sound is the fixed point.
//
// IIR FEEDBACK: the energy estimators and gain slews are one-pole recurrences —
// this target is built with _IIR_COPTS (no -ffast-math), same doctrine as the
// biquad. Update() is RT-safe: no allocation, control-rate transcendentals only.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_STEERING_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_STEERING_H_

#include <array>
#include <cstddef>

#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

class BandSteering {
 public:
  using BandBuffer = std::array<f32, kMaxBands>;

  // Configure sets the steering strength (amount -> separation contrast
  // exponent gamma = 1 + 3*amount) and depth (decorrelated -> deeper echoes),
  // and clears state. Non-RT.
  void Configure(f32 amount, f32 depth, std::size_t count);

  // Reset clears the estimators and returns all gains to unity.
  void Reset();

  // Update advances the per-band energy estimators with one sample's band
  // pair, refreshes steering targets at control rate, and slews the applied
  // gains. Call once per sample, before reading GainsL/GainsR. RT-safe.
  void Update(const BandBuffer& bl, const BandBuffer& br);

  // GainsL/GainsR are the current per-band echo write gains.
  const BandBuffer& GainsL() const { return gl_; }
  const BandBuffer& GainsR() const { return gr_; }

 private:
  void RefreshTargets();

  BandBuffer el_{};  // smoothed L band energy
  BandBuffer er_{};  // smoothed R band energy
  BandBuffer ec_{};  // smoothed L*R cross product (correlation numerator)
  BandBuffer gl_{};  // applied write gains (slewed)
  BandBuffer gr_{};
  BandBuffer tl_{};  // target write gains (control-rate)
  BandBuffer tr_{};
  f32 gamma_ = 1.0f;
  f32 depth_ = 0.0f;
  std::size_t count_ = 0;
  int countdown_ = 0;
  bool active_ = false;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_STEERING_H_
