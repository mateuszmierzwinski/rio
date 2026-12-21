// AmbientSplit — per-bin primary/ambient decomposition (CLAUDE.md, the
// immersive reconstruction algorithm). For every frequency bin it maintains the
// smoothed 2x2 inter-channel covariance
//
//     [ Pl   C  ]        C = E[L conj(R)]
//     [ C*   Pr ]
//
// and takes its eigenvalues in closed form:
//
//     lambda± = ( Pl + Pr ± sqrt( (Pl-Pr)^2 + 4|C|^2 ) ) / 2
//
// lambda+ is the power of the COHERENT part of that bin — one direction in the
// stereo field: an instrument, a voice, the thing the mix placed there.
// lambda- is the power of the DIFFUSE part — the ambience already recorded in
// the master (hall tail, room, decorrelated layers). This is the eigen-form of
// the passive matrix Dolby Surround extracts with L-R, which is the degenerate
// single-band case of it.
//
// The split is returned as ONE amplitude weight w per bin (the smoothed
// diffuseness): the caller routes w*X to the ambient renderer and (1-w)*X
// straight through. The weight is deliberately shared by both channels, so the
// split preserves the bin's inter-channel level difference in both parts and
// cannot shift the image; and being an AMPLITUDE weight it reconstructs exactly
// (w + (1-w) = 1) when the renderer is neutral. A power-complementary split
// (gp^2 + ga^2 = 1) would sum back to +3 dB on a fully diffuse bin, since the
// two parts are collinear until the renderer decorrelates them.
//
// THE NOISE FLOOR: even after bias correction a perfectly coherent bin resolves
// to a small non-zero weight (~0.03) because the estimate is made from finite
// evidence. A floor subtracts that away, so a coherent source resolves to
// EXACTLY zero and is passed through bit-exactly rather than nearly so — on a
// pure mono tone the residual was otherwise a 0.3 dB image shift.
//
// WHY THE SMOOTHING IS LOAD-BEARING: a single frame's covariance is rank 1 by
// construction (lambda- == 0 always), so the cross-frame EMA is what makes the
// decomposition exist at all. A purely coherent source — mono, or any single
// panned source — keeps lambda- at 0 and therefore gets NO ambience extracted
// and is passed through untouched; that is the algorithm's safety guarantee.
//
// IIR FEEDBACK: the covariance estimators are one-pole recurrences, so this is
// an _IIR_COPTS target (no -ffast-math), same doctrine as the biquad.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_AMBIENT_SPLIT_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_AMBIENT_SPLIT_H_

#include <array>
#include <cstddef>

#include "third_party/c/audiologic/core/dsp/types.h"
#include "third_party/c/audiologic/core/dsp/wola.h"

namespace audiologic {

class AmbientSplit {
 public:
  using BinArray = std::array<f32, kWolaBins>;

  // Configure sets the bin range the split is estimated over and clears state.
  // Bins outside it are left entirely alone by the caller. Non-RT.
  void Configure(std::size_t low_bin, std::size_t high_bin);

  // Reset clears the estimators back to "everything is primary".
  void Reset();

  // Update advances the covariance estimators with one frame's spectra and
  // refreshes the per-bin gains. RT-safe (called once per WOLA hop).
  void Update(const StereoSpectrum& spectrum);

  // Weight is the per-bin ambient fraction w = 2*lambda-/(lambda+ + lambda-),
  // smoothed across frequency: 0 = one coherent direction (a source — passed
  // through untouched), 1 = fully decorrelated (all of it is the diffuse field).
  const BinArray& Weight() const { return smooth_w_; }

  // Headroom is how much room a bin has left to be widened: (M-S)/(M+S) clamped
  // to [0,1] from its mid and side power. 1 = entirely centred, 0 = already at or
  // past mid/side balance, in which case a renderer must leave it alone.
  const BinArray& Headroom() const { return smooth_headroom_; }

  // CrossReal/CrossImag are the smoothed correlations between a bin's mid and
  // side components, normalised to [-1, 1]: Re(m conj s) = (Pl-Pr)/4 is the pan
  // imbalance and Im(m conj s) = -Im(C)/2 the inter-channel phase difference.
  //
  // They matter because a mid/side rotation is DIRECTIONAL whenever they are
  // non-zero: a bin's side power under a rotation is
  //
  //     |S'|^2 = (M+S)/2 - ((M-S)/2) cos 2a + X sin 2a
  //
  // so one sign of the angle moves energy into the sides and the other cancels
  // the side signal outright. Studio widening correlates mid and side in exactly
  // that way, which is why applying a fixed pattern angle collapsed a spread-out
  // vocal into the middle of the head. A renderer uses these to suppress the
  // destructive direction.
  const BinArray& CrossReal() const { return cross_r_; }
  const BinArray& CrossImag() const { return cross_i_; }

 private:
  void UpdateOneBin(const StereoSpectrum& s, std::size_t i);
  void SmoothAcrossBins();

  BinArray pl_{}, pr_{};    // smoothed channel powers
  BinArray cr_{}, ci_{};    // smoothed complex cross-spectrum
  BinArray raw_{};          // per-bin diffuseness before frequency smoothing
  BinArray w_{};            // smoothed ambient weight
  BinArray headroom_{};                     // room to widen: (M-S)/(M+S)
  BinArray smooth_headroom_{}, smooth_w_{};  // widely smoothed across frequency
  BinArray raw_cross_r_{}, raw_cross_i_{};  // before frequency smoothing
  BinArray cross_r_{}, cross_i_{};          // mid/side correlation, smoothed
  std::size_t low_bin_ = 0;
  std::size_t high_bin_ = 0;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_AMBIENT_SPLIT_H_
