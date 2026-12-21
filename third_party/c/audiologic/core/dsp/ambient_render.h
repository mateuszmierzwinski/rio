// AmbientRenderer — reconstructs the diffuse field AROUND the listener
// (CLAUDE.md, the immersive reconstruction algorithm). It consumes the per-bin
// ambient weight from AmbientSplit and rewrites one WOLA frame.
//
// NOTHING HERE IS DELAYED OR REPEATED. There is no delay line, no reflection, no
// reverb tail; envelopment is built out of the only two cues that carry it —
// inter-channel coherence, and the distribution of level and phase across
// frequency.
//
// THE FORM: per bin, the stereo pair is multiplied by a UNITARY 2x2 transform
// whose angles are scaled by that bin's ambient weight w:
//
//   1. a mid<->side rotation by rho(k)*w — turning correlated ambience into
//      out-of-phase content, which is what a surround channel actually is (the
//      cue Dolby Surround carries in L-R). rho(k) ALTERNATES SIGN across
//      frequency: a fixed sign would rotate every bin the same way and drag the
//      whole field toward one channel, so the sign pattern is what keeps the
//      image centred while each bin is individually decorrelated.
//   2. a conjugate phase rotation e^{+j phi(k)} / e^{-j phi(k)} — a
//      frequency-dependent inter-channel time difference. This is the cue the
//      ear uses for direction, and it is what disperses different harmonics to
//      different apparent azimuths: "harmonics around you".
//
// Scaling the ANGLES by w, rather than splitting the bin and adding a rendered
// copy back, is what makes the whole thing exact:
//
//   * w = 0 (a coherent source: a voice, a lead instrument, anything mono) gives
//     the identity transform, so the source is untouched BIT-EXACTLY — not
//     approximately, and with no dependence on tolerances or gain bookkeeping;
//   * every other bin is transformed unitarily, so bin energy is preserved
//     exactly no matter how far the field is re-placed;
//   * a split-and-re-sum formulation cannot do either: the rendered copy stays
//     coherent with what it was split from, so the two amplitudes add and a
//     mostly-mono mix comes out with a boosted, coloured centre.
//
// The only deliberate magnitude changes are then two per-bin scalars, both also
// scaled by w so a coherent source never sees them: a mild HRTF-derived
// rear-ness curve (pinna-shadow dip through 3-6 kHz, notch near 9 kHz, slight
// lift below 1 kHz) so the field reads as behind rather than merely wide, and
// the ambience_depth level.
//
// WHY IT IS NOT AN ECHO — the bound: phi(k) is a sum of two slow sinusoids in
// bin index, so the group delay it can introduce is bounded analytically by
//   max|dphi/dk| * N/(2pi) = phi_rms * spread * 31.8 samples
// i.e. <= ~0.5 ms at full spread. That is inside the binaural
// direction-finding window (an inter-channel time difference, which the ear
// fuses into one lateralised image) and two orders of magnitude below the ~25 ms
// where a delay begins to be heard as a separate arrival. A phase pattern that
// varied FAST across bins would be a filter with a long impulse response — an
// echo in disguise — which is exactly what the slow patterns here prevent, and
// what AmbientRenderer.PhaseDispersionGroupDelayStaysSubMillisecond measures.
//
// direct_spread disperses the COHERENT share instead: the phase angle is
// interpolated as spread*w + direct_spread*(1-w), so at direct_spread = 0 a
// source keeps its exact place, and above 0 its partials spread in azimuth too.
// The rotation is never applied to the coherent share — decorrelating an actual
// instrument is what smears timbre.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_AMBIENT_RENDER_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_AMBIENT_RENDER_H_

#include <array>
#include <cstddef>

#include "third_party/c/audiologic/core/config.h"
#include "third_party/c/audiologic/core/dsp/ambient_split.h"
#include "third_party/c/audiologic/core/dsp/types.h"
#include "third_party/c/audiologic/core/dsp/wola.h"

namespace audiologic {

class AmbientRenderer {
 public:
  // Configure precomputes the per-bin angle and colour tables for the given
  // amounts and playback target. spread = 0 with unity depth makes the renderer
  // an exact identity. Non-RT.
  void Configure(f32 spread, f32 depth, f32 direct_spread, RenderTarget target);

  // Low/HighBin bound the rendered range. Bass below LowBin is never touched
  // (mono-safe: a diffuse bass field muddies speakers and destabilises the
  // image) and air above HighBin is left alone. The bass guard sits higher for
  // speakers than for headphones because of acoustic crosstalk.
  std::size_t LowBin() const { return low_bin_; }
  std::size_t HighBin() const { return high_bin_; }

  // Reset clears the balance servo's state.
  void Reset();

  // Render rewrites one frame in place from the split's weights, keeping the
  // spectrum conjugate-symmetric. RT-safe (the servo state is preallocated).
  void Render(StereoSpectrum& spectrum, const AmbientSplit& split);

 private:
  void RenderOneBin(StereoSpectrum& s, std::size_t i,
                    const AmbientSplit& split) const;
  f32 BinGain(std::size_t i, f32 weight) const;
  std::size_t BandOf(std::size_t bin) const;
  f32 BandPosition(std::size_t bin) const;
  f32 InterpolateTrim(const std::array<f32, 8>& trim, f32 position) const;
  void UpdateBalance(const StereoSpectrum& before, const StereoSpectrum& after);
  void ApplyBalance(StereoSpectrum& s) const;

  using BinArray = std::array<f32, kWolaBins>;

  BinArray rho_{};        // full-scale mid<->side angle, sign-alternating
  BinArray phi_{};        // full-scale ambient phase-dispersion angle
  BinArray direct_phi_{};  // full-scale angle for the coherent share
  BinArray rear_{};       // full-scale rear-ness magnitude (1 = flat)
  // THE BALANCE SERVO. Each of these angles displaces one bin laterally, and only
  // their alternation across frequency turns that into width rather than panning —
  // but at low frequencies there are too few bins to alternate over, and that is
  // exactly where the ear localises by phase. So the net left/right balance is
  // measured per band and restored, which makes "the reconstruction never moves
  // the image sideways" a property of the code rather than of pattern tuning.
  // Two servos, because a source can be pulled sideways two ways: by level and by
  // time. The level trim restores each band's left/right energy split; the phase
  // trim restores each band's mean inter-channel phase, which is the cue the ear
  // uses below about 1.5 kHz and which no amount of energy balancing would show.
  static constexpr std::size_t kBalanceBands = 8;
  std::array<f32, kBalanceBands> trim_l_{};
  std::array<f32, kBalanceBands> trim_r_{};
  std::array<f32, kBalanceBands> trim_phase_{};

  f32 depth_ = 1.0f;
  f32 spread_ = 0.0f;
  std::size_t low_bin_ = 4;
  std::size_t high_bin_ = 341;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_AMBIENT_RENDER_H_
