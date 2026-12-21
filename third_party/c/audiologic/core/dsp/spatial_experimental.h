// ExperimentalStage — the evaluation slot for the spatial algorithm under
// development (`spatial_algorithm: "experimental"`, live-switchable), currently
// occupied by:
//
//   IMMERSIVE RECONSTRUCTION FROM TWO CHANNELS — deep and enveloping, with
//   nothing echoed. The goal is the sensation of sitting INSIDE the sound
//   rather than listening to it across a room, so the algorithm adds no
//   reflections whatsoever: it finds the spatial information already present in
//   the master and re-places it around the listener.
//
// Per frequency bin of a 1024-point WOLA frame:
//
//   1. AmbientSplit takes the eigenvalues of the smoothed 2x2 inter-channel
//      covariance. The larger one is the coherent source in that bin; the
//      smaller one is the diffuse field already recorded around it. (Dolby
//      Surround's L-R matrix is the single-band, coarse case of this.)
//   2. The coherent part is left exactly where the mix put it, so voices,
//      instruments and the centre image do not move at all — unless
//      direct_spread is raised deliberately.
//   3. AmbientRenderer reconstructs the diffuse part around the listener using
//      only coherence, level and frequency-dependent phase — no delays — with a
//      mild HRTF-derived rear-ness curve so the bed reads as behind rather than
//      merely wide, and a sub-millisecond bounded group delay so it can never
//      become an echo.
//
// Knobs: ambience_spread (how far the field is re-placed; 0 = the whole stage is
// a bit-exact identity and is bypassed for zero latency), ambience_depth (its
// level; 1.0 = energy-exact), direct_spread (0 = direct sound untouched),
// render_target (speakers | headphones). Everything echo-specific is ignored.
//
// Latency: kWolaLatency (~21.3 ms) when active, 0 when bypassed. The dry
// reference is the raw input on a matched delay, so wet/dry blends the
// reconstruction against the untouched original.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_EXPERIMENTAL_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_EXPERIMENTAL_H_

#include <cstddef>

#include "third_party/c/audiologic/core/config.h"
#include "third_party/c/audiologic/core/dsp/ambient_render.h"
#include "third_party/c/audiologic/core/dsp/ambient_split.h"
#include "third_party/c/audiologic/core/dsp/delay_line.h"
#include "third_party/c/audiologic/core/dsp/spatial_stage.h"
#include "third_party/c/audiologic/core/dsp/types.h"
#include "third_party/c/audiologic/core/dsp/wola.h"

namespace audiologic {

class ExperimentalStage : public SpatialStage, private SpectrumTransform {
 public:
  void Configure(const ProcessorConfig& cfg) override;
  void Reset() override;

  std::size_t Latency() const override { return active_ ? kWolaLatency : 0; }

  SpatialFrame Process(f32 l, f32 r) override;

  // Weight exposes the per-bin ambient fraction the split is currently
  // resolving, for diagnostics and tests.
  const AmbientSplit::BinArray& Weight() const { return split_.Weight(); }

 private:
  // Apply runs the split and the reconstruction on one frame (WolaEngine calls
  // this on the audio thread).
  void Apply(StereoSpectrum& spectrum) override;

  WolaEngine wola_{};
  AmbientSplit split_{};
  AmbientRenderer render_{};
  // The dry reference is the RAW input delayed to match the frame, so
  // wet_dry_ratio really does blend reconstruction against untouched.
  DelayLine dry_l_{};
  DelayLine dry_r_{};
  bool active_ = false;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_EXPERIMENTAL_H_
