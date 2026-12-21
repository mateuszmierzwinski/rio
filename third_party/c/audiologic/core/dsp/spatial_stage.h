// SpatialStage — the pluggable spatial-widening algorithm (CLAUDE.md, Rule 7:
// the Processor depends on this interface, never on a concrete algorithm). One
// stage owns everything between the raw input frame and the shared output
// chain; the Processor keeps only what every algorithm shares: the output stage
// (Haas → HPF → treble shelf → limiter) and the wet/dry blend.
//
// Implementations:
//   EchoWidenerStage  (spatial_echo.h)         — the shipped default
//   ExperimentalStage (spatial_experimental.h) — the evaluation slot
//
// RT contract: Configure/Reset are non-RT (they allocate and precompute);
// Process runs on the audio thread and must not allocate, lock or do I/O.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_STAGE_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_STAGE_H_

#include <cstddef>
#include <memory>

#include "third_party/c/audiologic/core/config.h"
#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

// SpatialFrame is one processed frame plus the dry reference it must be blended
// against. A stage that delays its input returns the DELAYED input as `dry`, so
// the wet/dry blend stays sample-aligned whatever the stage's latency is.
struct SpatialFrame {
  StereoSample wet;
  StereoSample dry;
};

class SpatialStage {
 public:
  virtual ~SpatialStage() = default;

  // Configure (re)builds all state from cfg. Non-RT.
  virtual void Configure(const ProcessorConfig& cfg) = 0;

  // Reset clears the signal state without touching the configuration.
  virtual void Reset() = 0;

  // Latency reports the samples of delay the stage adds (0 = none).
  virtual std::size_t Latency() const = 0;

  // Process runs one input frame and returns the wet result with its aligned
  // dry reference. RT-safe.
  virtual SpatialFrame Process(f32 l, f32 r) = 0;
};

// MakeSpatialStage returns the stage selected by `algorithm`, as the interface
// (Rule 7.2). Allocates — call it at Configure time, never from the RT thread.
std::unique_ptr<SpatialStage> MakeSpatialStage(SpatialAlgorithm algorithm);

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_STAGE_H_
