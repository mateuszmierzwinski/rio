#include "third_party/c/audiologic/core/dsp/spatial_experimental.h"

namespace audiologic {
namespace {

static_assert(kWolaLatency < kMaxDelayFrames,
              "the dry alignment line must be able to hold the frame latency");

// NeedsProcessing reports whether the configuration asks for anything at all.
// With no spread, no direct spread and unity depth the stage is a mathematical
// identity, so it is bypassed outright and costs zero latency and zero CPU.
bool NeedsProcessing(const ProcessorConfig& cfg) {
  return cfg.ambience_spread > 0.0f || cfg.direct_spread > 0.0f ||
         cfg.ambience_depth != 1.0f;
}

}  // namespace

void ExperimentalStage::Configure(const ProcessorConfig& cfg) {
  active_ = NeedsProcessing(cfg);
  if (active_) {
    wola_.Configure();
    render_.Configure(cfg.ambience_spread, cfg.ambience_depth,
                      cfg.direct_spread, cfg.render_target);
    split_.Configure(render_.LowBin(), render_.HighBin());
  }
  Reset();
}

void ExperimentalStage::Reset() {
  wola_.Reset();
  split_.Reset();
  render_.Reset();
  dry_l_.Reset();
  dry_r_.Reset();
}

void ExperimentalStage::Apply(StereoSpectrum& spectrum) {
  split_.Update(spectrum);
  render_.Render(spectrum, split_);
}

SpatialFrame ExperimentalStage::Process(f32 l, f32 r) {
  if (!active_) return SpatialFrame{StereoSample{l, r}, StereoSample{l, r}};
  dry_l_.Write(l);
  dry_r_.Write(r);
  const StereoSample wet = wola_.Process(l, r, *this);  // input from a frame ago
  return SpatialFrame{wet, StereoSample{dry_l_.Read(kWolaLatency),
                                        dry_r_.Read(kWolaLatency)}};
}

}  // namespace audiologic
