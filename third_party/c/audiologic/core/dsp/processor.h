// Processor — the DSP composition root for the audio path. It owns the parts
// every algorithm shares and delegates the widening itself to a SpatialStage
// selected by cfg.spatial_algorithm (Rule 7 — it depends on the interface, not
// on a concrete algorithm):
//
//   input → SpatialStage (see spatial_stage.h) → output stage (Haas → 10 Hz
//   HPF → treble shelf → limiter) → wet/dry blend against the stage's own,
//   latency-aligned dry reference → output
//
// Configure/Reset are non-RT (they allocate and precompute); ProcessFrame/
// ProcessMono/ProcessBlock are RT-safe: no allocation, no locks, no I/O.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_PROCESSOR_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_PROCESSOR_H_

#include <cstddef>
#include <memory>

#include "third_party/c/audiologic/core/config.h"
#include "third_party/c/audiologic/core/dsp/output_stage.h"
#include "third_party/c/audiologic/core/dsp/spatial_stage.h"
#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

class Processor {
 public:
  // Configure (re)builds the entire pipeline from cfg, including the spatial
  // stage cfg.spatial_algorithm selects. Non-RT.
  void Configure(const ProcessorConfig& cfg);

  // Reset clears all filter and delay state.
  void Reset();

  // Latency returns the pipeline's added latency, which is the selected
  // stage's: 0 when it delays nothing (the dry path then passes straight
  // through), else the stage's frame. The wet/dry blend is always aligned.
  std::size_t Latency() const { return stage_ ? stage_->Latency() : 0; }

  // HaasDelaySamples returns the broadband Haas delay in samples (0 = disabled).
  std::size_t HaasDelaySamples() const { return haas_delay_; }

  // Stage exposes the running spatial algorithm for diagnostics and tests, as
  // the interface; null until Configure has run.
  const SpatialStage* Stage() const { return stage_.get(); }

  // ProcessFrame runs one stereo frame through the pipeline. RT-safe. An
  // unconfigured Processor passes its input through untouched.
  StereoSample ProcessFrame(f32 l, f32 r);

  // ProcessMono duplicates a mono sample into both channels (pseudo-stereo: an
  // asymmetric stage decorrelates the two channels). RT-safe.
  StereoSample ProcessMono(f32 x) { return ProcessFrame(x, x); }

  // ProcessBlock processes an interleaved buffer in place. channels >= 2:
  // widens ch0/1 and passes ch2..N through unmodified. channels < 2 is a no-op
  // (callers expand mono to stereo first). RT-safe.
  void ProcessBlock(f32* buf, std::size_t frames, std::size_t channels);

 private:
  StereoSample Blend(StereoSample wet, StereoSample dry) const;

  std::unique_ptr<SpatialStage> stage_;
  OutputStage output_{};

  std::size_t haas_delay_ = 0;
  f32 wet_ = 1.0f;
  f32 dry_ = 0.0f;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_PROCESSOR_H_
