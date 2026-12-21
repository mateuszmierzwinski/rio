// DeepFieldStage — Algorithm C, `spatial_algorithm: "deep_field"`
// (DEEP_FIELD.md). It places a source at a distance inside a synthesized,
// boundary-less field.
//
// It exists because neither other algorithm can: the echo widener has no
// distance model at all, and the immersive algorithm is guaranteed BY TEST to
// pass a coherent source through bit-exactly — and a dry trumpet is a coherent
// source. Distance requires energy that arrives later than the direct sound,
// which the immersive algorithm's "no added impulse response" rule forbids.
//
// So this stage trades that rule for a weaker one: energy may arrive late, but
// no discrete event may ever be audible — dense from the first millisecond,
// aperiodic, spectrally smooth (DEEP_FIELD.md §1.1). FieldSynth is what
// satisfies it; DistanceStage is what makes the result read as distance rather
// than as reverb.
//
//   input -> DistanceStage -> direct (gain + air tilt) ----------------+
//                          -> three layered sends -> FieldSynth -> field
//                                                                      |
//                                            direct + field ----------> wet
//
// Latency is ZERO: unlike both frequency-domain algorithms this is entirely
// time-domain, so the dry reference is the input itself and wet/dry needs no
// alignment. Neutral (distance = 1 with the field muted) is a bit-exact bypass.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_DEEPFIELD_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_DEEPFIELD_H_

#include <cstddef>

#include "third_party/c/audiologic/core/config.h"
#include "third_party/c/audiologic/core/dsp/coherence_gate.h"
#include "third_party/c/audiologic/core/dsp/distance_stage.h"
#include "third_party/c/audiologic/core/dsp/field_synth.h"
#include "third_party/c/audiologic/core/dsp/spatial_stage.h"
#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

class DeepFieldStage : public SpatialStage {
 public:
  void Configure(const ProcessorConfig& cfg) override;
  void Reset() override;

  std::size_t Latency() const override { return 0; }

  SpatialFrame Process(f32 l, f32 r) override;

  // Distance and Gate expose the stages for diagnostics and tests.
  const DistanceStage& Distance() const { return distance_; }
  const CoherenceGate& Gate() const { return gate_; }

 private:
  CoherenceGate gate_{};
  DistanceStage distance_{};
  FieldSynth field_{};
  bool active_ = false;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_DEEPFIELD_H_
