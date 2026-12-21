#include "third_party/c/audiologic/core/dsp/spatial_deepfield.h"

namespace audiologic {
namespace {

// The neutral point: the source is where the mix put it and there is no field.
// Anything else engages the stage.
constexpr f32 kFieldSilenceDb = -40.0f;

bool NeedsProcessing(const ProcessorConfig& cfg) {
  return cfg.distance > 1.0f || cfg.field_level_db > kFieldSilenceDb;
}

}  // namespace

void DeepFieldStage::Configure(const ProcessorConfig& cfg) {
  active_ = NeedsProcessing(cfg);
  if (active_) {
    distance_.Configure(cfg.distance, cfg.air, cfg.field_level_db);
    field_.Configure(cfg.field_size_s, cfg.envelopment, cfg.render_target);
    gate_.Configure(cfg.recycle);
  }
  Reset();
}

void DeepFieldStage::Reset() {
  gate_.Reset();
  distance_.Reset();
  field_.Reset();
}

SpatialFrame DeepFieldStage::Process(f32 l, f32 r) {
  if (!active_) return SpatialFrame{StereoSample{l, r}, StereoSample{l, r}};
  // The field is fed a coherence-gated copy: material that is already diffuse
  // does not get a second space built on top of it. The direct path is untouched.
  gate_.Observe(l, r);
  const StereoSample send = gate_.Shape(l, r);
  const DistanceFrame frame = distance_.Process(l, r, send.left, send.right);
  const StereoSample field = field_.Process(frame.sends, frame.early);
  // The direct sound and the field are uncorrelated by construction — the field
  // has been through a velvet diffuser and the FDN — so these sum as powers,
  // not as amplitudes (DEEP_FIELD.md §4.4).
  const StereoSample wet{frame.direct.left + field.left,
                         frame.direct.right + field.right};
  return SpatialFrame{wet, StereoSample{l, r}};
}

}  // namespace audiologic
