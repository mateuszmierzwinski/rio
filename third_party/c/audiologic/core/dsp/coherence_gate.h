// CoherenceGate — deep_field's answer to "do not put a space around a space"
// (DEEP_FIELD.md milestone M3).
//
// The field synthesizer is additive: it invents ambience and adds it. On a dry
// recording that is exactly the point, and on a record that already carries a
// beautiful hall it is mud — reverb on top of reverb, the failure the immersive
// algorithm's own history warned about. So the send is weighted by how diffuse
// the material already is, per frequency band:
//
//     send_gain(band) = 1 + w(band) * (recycle - 1)
//
// where w is the ambient weight of AmbientSplit — 0 for a coherent source, 1 for
// a fully decorrelated one. A dry trumpet is sent at full level; a wide reverb
// tail is sent at `recycle`, which defaults to nothing at all.
//
// ANALYSIS ONLY. The weight comes from a WOLA analysis (WolaEngine::Analyse: no
// inverse transform, no overlap-add), and the audio never leaves the time domain
// — it is gated by BandSplit, whose bands sum to their input exactly. So the
// stage keeps its zero latency, and the control signal simply lags the audio by
// one frame, which is what a control signal is allowed to do.
//
// FEEDBACK PATH (the band splitter and the gain slews): compiled strictly.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_COHERENCE_GATE_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_COHERENCE_GATE_H_

#include <array>
#include <cstddef>

#include "third_party/c/audiologic/core/dsp/ambient_split.h"
#include "third_party/c/audiologic/core/dsp/band_split.h"
#include "third_party/c/audiologic/core/dsp/types.h"
#include "third_party/c/audiologic/core/dsp/wola.h"

namespace audiologic {

class CoherenceGate : private SpectrumTransform {
 public:
  // Configure sets how much of an already-diffuse signal still reaches the
  // field: 0 sends none of it, 1 disables the gate entirely (and is then a
  // bit-exact pass-through, since the band splitter reconstructs exactly).
  void Configure(f32 recycle);
  void Reset();

  // Observe feeds the analysis. Call once per sample, before Shape.
  void Observe(f32 l, f32 r);

  // Shape returns the send signal: the input with each band scaled by how dry
  // that band is. RT-safe.
  StereoSample Shape(f32 l, f32 r);

  // BandGain exposes a band's current send gain (diagnostics and tests).
  f32 BandGain(std::size_t band) const { return gain_[band]; }

 private:
  void Apply(StereoSpectrum& spectrum) override;

  WolaEngine wola_{};
  AmbientSplit split_{};
  BandSplit split_left_{};
  BandSplit split_right_{};
  std::array<f32, kSplitBands> target_{};
  std::array<f32, kSplitBands> gain_{};
  std::array<std::size_t, kWolaBins> band_of_bin_{};
  f32 recycle_ = 0.0f;
  bool active_ = false;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_COHERENCE_GATE_H_
