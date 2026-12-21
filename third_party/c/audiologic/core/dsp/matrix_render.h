// MatrixRender — the virtual channel bus rendered back to two channels.
//
// This is where a decoder built for four or five speakers becomes something a
// person with two speakers or a pair of headphones actually hears, so it is the
// half of the algorithm that decides whether any of it was worth doing.
//
// THE RENDER MOVES THE SURROUND SHARE, IT DOES NOT DUPLICATE IT. A home decoder
// leaves the fronts alone (L = Lt, R = Rt) and sends the surround to separate
// speakers; the duplication is harmless because the rears are somewhere else in
// the room. Fold that literally back into two channels and the surround share
// is counted twice: measured on ordinary stereo, +1.8 dB of level and a
// side-heavy image, which fails the loudness bound this algorithm is held to
// and is what "sounds muddy" means in a decoder review.
//
// So the renderer EXTRACTS what it is about to place. The fronts lose the
// surround component, and it comes back delayed, coloured and (on the steered
// decoder) cross-fed to the other ear. The extraction fraction is
//
//     e = rho - sqrt(rho^2 - g^2)
//
// where rho is the measured correlation between the front and the counterpart it
// is about to give up. That is the exact solution of e^2 - 2*rho*e + g^2 = 0 —
// the condition for the energy removed and the energy placed to cancel — and rho
// has to be MEASURED rather than assumed, because the steering changes it: with
// a fixed fraction the block level swung 1.8 dB as the servo worked, which is
// the pumping every consumer decoder is remembered for. When no solution exists
// (rho < g, the placement is bigger than the correlated part it came from) the
// closest possible extraction is used and the level rises, which is what a
// listener asking for more surround than the carrier holds should expect.
//
// Mono safety falls out of the geometry for the passive decoder: its surround IS
// the difference signal, so every term the renderer adds is antisymmetric and
// vanishes in the mono sum exactly.
//
// The steered decoder cannot have that, and the reason is arithmetic rather than
// a shortcoming: an antisymmetric pair is one-dimensional, so two INDEPENDENT
// rear channels cannot both survive a mono fold. Suppressing the rear pair's
// common mode was tried and is wrong here — on ordinary stereo that component
// carries most of the surround content (the difference signal arrives in the
// quadrature pair as common mode), and removing it cost 3 dB of level while
// making the steering-dependent level swing worse. So `matrix_steer` trades mono
// compatibility for independent rears, and says so: its mono sum moves by up to
// about 2 dB, where `matrix_surround` is exact.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_MATRIX_RENDER_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_MATRIX_RENDER_H_

#include <array>
#include <cstddef>

#include "third_party/c/audiologic/core/config.h"
#include "third_party/c/audiologic/core/dsp/biquad.h"
#include "third_party/c/audiologic/core/dsp/delay_line.h"
#include "third_party/c/audiologic/core/dsp/matrix_decode.h"
#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

// Time placement. The passive decoder's 20 ms is the original home decoder's
// surround delay; the steered decoder needs less because its surrounds are
// separated rather than merely different. Both sit inside the ~25 ms fusion
// zone, so they are heard as position rather than as an echo.
inline constexpr f32 kSurroundDelayMs = 20.0f;
inline constexpr f32 kSteerSurroundDelayMs = 10.0f;

// The opposite-ear cue: a quiet, slightly later copy in the other channel is
// what makes a surround read as behind-and-around rather than as a hole.
inline constexpr f32 kRearCrossfeedDb = -6.0f;
inline constexpr f32 kRearItdMs = 0.7f;

// Base level of the placed surround, before `surround_gain`.
inline constexpr f32 kRearBaseDb = -3.0f;

// Rear-ness colour: the pinna-shadow curve of WHITEPAPER.md 4.6, realised here
// as three peaking biquads because that section's version lives in the WOLA
// domain and cannot be reused in a time-domain algorithm. The cascade is
// normalised to unit energy at Configure — an un-normalised net-negative colour
// quietens exactly the content it is placing, which is failure 9.4, and this
// time the normalisation is there before it ships rather than after.
inline constexpr std::size_t kColourBells = 3;
inline constexpr f32 kColourHz[kColourBells] = {4500.0f, 9000.0f, 700.0f};
inline constexpr f32 kColourDb[kColourBells] = {-2.5f, -1.5f, 1.0f};
inline constexpr f32 kColourWidthOct[kColourBells] = {1.0f, 0.7f, 1.5f};

// Profile strength, the same reasoning as every other playback profile here:
// speakers already get crosstalk for free and a strong cue narrows the sweet
// spot; headphones get the curve in full.
inline constexpr f32 kRearScaleSpeakers = 0.6f;
inline constexpr f32 kRearScaleHeadphones = 1.0f;

class MatrixRender {
 public:
  // Configure builds the colour cascade, the delays and the gains. `stereo_rear`
  // selects the steered decoder's behaviour: independent surrounds with
  // cross-feed, rather than one antisymmetric mono surround.
  void Configure(const ProcessorConfig& cfg, bool stereo_rear);

  void Reset();

  // Render folds the bus into two channels. RT-safe.
  StereoSample Render(const MatrixBus& bus);

  // ColourMagnitudeDb reports the colour cascade's response, for the
  // normalisation test. Non-RT.
  f32 ColourMagnitudeDb(f32 hz) const;

 private:
  void BuildColour(f32 scale);
  f32 NormaliseColour() const;
  StereoSample PlaceSurround(f32 left, f32 right);
  f32 Colour(std::size_t channel, f32 x);
  void TrackBalance(f32 front_left, f32 front_right, f32 counterpart_left,
                    f32 counterpart_right);
  f32 Extraction() const;

  std::array<std::array<Biquad, kColourBells>, kStereo> colour_{};
  std::array<DelayLine, kStereo> surround_delay_{};
  std::array<DelayLine, kStereo> crossfeed_delay_{};
  std::size_t delay_samples_ = 0;
  std::size_t crossfeed_samples_ = 0;
  f32 colour_makeup_ = 1.0f;
  f32 rear_gain_ = 0.0f;
  // Slow correlators feeding the extraction solution above. One pole each, about
  // a fifth of a second: fast enough to follow a mix, far slower than the
  // steering it is compensating, or it would chase its own tail.
  f32 track_ = 0.0f;
  f32 cross_energy_ = 0.0f;
  f32 counterpart_energy_ = 0.0f;
  f32 crossfeed_ = 0.0f;
  bool stereo_rear_ = false;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_MATRIX_RENDER_H_
