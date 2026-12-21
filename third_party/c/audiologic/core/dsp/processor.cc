#include "third_party/c/audiologic/core/dsp/processor.h"

#include <cmath>

#include "third_party/c/audiologic/core/dsp/portable_math.h"

namespace audiologic {
namespace {

// Output-protection constants (CLAUDE.md): 10 Hz DC-blocking high-pass and a
// -0.3 dBFS soft-knee ceiling.
constexpr f32 kOutputHighpassHz = 10.0f;
constexpr f32 kCeilingDb = -0.3f;

// BassTrimDb converts the bass knob's linear fraction into shelf decibels.
// Exactly 1.0 must return exactly 0, which is what makes the default a skipped
// filter rather than a nominally flat one.
f32 BassTrimDb(f32 level) {
  return level >= 1.0f ? 0.0f : Db(level);
}

}  // namespace

void Processor::Configure(const ProcessorConfig& cfg) {
  stage_ = MakeSpatialStage(cfg.spatial_algorithm);
  stage_->Configure(cfg);
  haas_delay_ = cfg.haas_delay_ms > 0.0f ? ClampDelaySamples(cfg.haas_delay_ms) : 0;
  output_.Configure(OutputParams{kOutputHighpassHz, kCeilingDb, haas_delay_,
                                 cfg.haas_channel == HaasChannel::kLeft,
                                 cfg.treble_shelf_hz, cfg.treble_shelf_db,
                                 BassTrimDb(cfg.bass_level)});
  wet_ = cfg.wet_dry_ratio;
  dry_ = 1.0f - cfg.wet_dry_ratio;
  Reset();
}

void Processor::Reset() {
  if (stage_) stage_->Reset();
  output_.Reset();
}

StereoSample Processor::Blend(StereoSample wet, StereoSample dry) const {
  return StereoSample{wet_ * wet.left + dry_ * dry.left,
                      wet_ * wet.right + dry_ * dry.right};
}

StereoSample Processor::ProcessFrame(f32 l, f32 r) {
  if (!stage_) return StereoSample{l, r};  // unconfigured: pass through
  const SpatialFrame frame = stage_->Process(l, r);
  return Blend(output_.Process(frame.wet), frame.dry);
}

void Processor::ProcessBlock(f32* buf, std::size_t frames,
                             std::size_t channels) {
  if (channels < kStereo) return;
  for (std::size_t i = 0; i < frames; ++i) {
    f32* frame = buf + i * channels;
    const StereoSample out = ProcessFrame(frame[0], frame[1]);
    frame[0] = out.left;
    frame[1] = out.right;
  }
}

}  // namespace audiologic
