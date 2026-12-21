#include "third_party/c/audiologic/core/dsp/distance_stage.h"

#include <algorithm>
#include <cmath>

namespace audiologic {
namespace {

// Where the three layers sit relative to the knob. Geometric, so they stay
// perceptually separated at every distance, and the near layer is the knob's
// literal value (DEEP_FIELD.md §3, implementation note).
constexpr std::array<f32, kFieldLayers> kLayerSpread{1.0f, 1.6f, 2.6f};

// Layer send weights, normalised below to unit power so the total field level is
// the knob's and not an accident of the weighting.
constexpr std::array<f32, kFieldLayers> kLayerWeight{0.30f, 0.45f, 0.25f};

constexpr f32 kDirectExponent = -1.0f;    // 1/d: -6 dB per doubling
constexpr f32 kSendExponent = -0.35f;     // the field falls far more slowly
constexpr f32 kAirCornerHz = 16000.0f;    // corner at d = 1
constexpr f32 kAirExponent = 0.8f;
// Floor under the SENDS' air corner. Without it the far layer's corner reaches
// 1.4 kHz at maximum distance, which removes more field energy than the distance
// law adds — the direct/reverberant ratio then rises with distance, inverting the
// primary cue. The direct path keeps the unfloored law, where darkening IS the
// cue. Raised from 2.5 kHz when the field's dense early path became its dominant
// share: that path is the send itself, so the sends' filtering now shows up in
// the field's level directly rather than behind the network's own damping.
constexpr f32 kSendAirFloorHz = 4000.0f;
constexpr f32 kMaxDistance = 8.0f;
constexpr f32 kPreBaseMs = 4.0f;
constexpr f32 kPreScaleMs = 18.0f;
constexpr f32 kPreMinMs = 2.0f;
constexpr f32 kPreMaxMs = 25.0f;
constexpr f32 kTwoPi = 6.28318530717958647692f;

// A field level this low is silence, and is the neutral point together with
// distance = 1 (DEEP_FIELD.md §5).
constexpr f32 kFieldSilenceDb = -40.0f;

f32 Clamp(f32 v, f32 lo, f32 hi) { return v < lo ? lo : (v > hi ? hi : v); }

// OnePoleCoefficient converts a corner frequency to a one-pole coefficient.
f32 OnePoleCoefficient(f32 corner_hz) {
  const f32 corner = Clamp(corner_hz, 20.0f, 0.45f * kSampleRate);
  return 1.0f - std::exp(-kTwoPi * corner / kSampleRate);
}

}  // namespace

void DistanceStage::Configure(f32 distance, f32 air, f32 field_level_db) {
  const f32 d = Clamp(distance, 1.0f, kMaxDistance);
  // DEEP_FIELD.md asks for both g_dir = 1/d (§3) and a total within 1.5 dB of
  // bypass (invariant 11). Those agree only if the level is normalised
  // afterwards: at distance 2 the direct sound alone is 6 dB down, and the field
  // at its default level replaces less than a decibel of that.
  //
  // The ratio is the cue, not the absolute level — the ear judges distance from
  // direct-versus-field and from air absorption, and a listener answers a level
  // drop with the volume knob. So the LAWS set the ratio and the compensation
  // restores the level: the direct path comes out at unity and the field rises
  // with distance, which is the same ratio and the same percept.
  const f32 makeup = std::pow(d, -kDirectExponent);
  direct_gain_ = std::pow(d, kDirectExponent) * makeup;
  // The direct path's air tilt fades in with distance, so distance = 1 leaves
  // the signal untouched however high `air` is set.
  air_blend_ = Clamp(air, 0.0f, 1.0f) * (d - 1.0f) / (kMaxDistance - 1.0f);
  const f32 direct_corner = kAirCornerHz / std::pow(d, kAirExponent);
  for (OnePole& pole : direct_air_) pole.a = OnePoleCoefficient(direct_corner);
  const f32 level = field_level_db <= kFieldSilenceDb
                        ? 0.0f
                        : std::pow(10.0f, field_level_db / 20.0f);
  f32 power = 0.0f;
  for (const f32 weight : kLayerWeight) power += weight * weight;
  const f32 norm = 1.0f / std::sqrt(power);
  for (std::size_t layer = 0; layer < kFieldLayers; ++layer) {
    const f32 layer_distance = d * kLayerSpread[layer];
    send_gain_[layer] =
        kLayerWeight[layer] * norm * level * std::pow(d, kSendExponent) * makeup;
    const f32 corner = std::max(kSendAirFloorHz,
                                kAirCornerHz / std::pow(layer_distance, kAirExponent));
    for (OnePole& pole : send_air_[layer]) pole.a = OnePoleCoefficient(corner);
    const f32 gap_ms = Clamp(kPreBaseMs + kPreScaleMs / layer_distance, kPreMinMs,
                             kPreMaxMs);
    predelay_[layer] = ClampDelaySamples(gap_ms);
  }
  Reset();
}

void DistanceStage::Reset() {
  for (auto& channels : send_air_) {
    for (OnePole& pole : channels) pole.state = 0.0f;
  }
  for (OnePole& pole : direct_air_) pole.state = 0.0f;
  for (DelayLine& line : predelay_line_) line.Reset();
}

DistanceFrame DistanceStage::Process(f32 l, f32 r, f32 send_l, f32 send_r) {
  DistanceFrame frame;
  // Direct path: distance gain, then the air tilt blended in by distance.
  const f32 dry_l = direct_gain_ * l;
  const f32 dry_r = direct_gain_ * r;
  frame.direct.left = dry_l + air_blend_ * (direct_air_[0].Process(dry_l) - dry_l);
  frame.direct.right = dry_r + air_blend_ * (direct_air_[1].Process(dry_r) - dry_r);
  // One copy for the early diffuser: the middle layer's placement, carrying the
  // whole send level, so its energy follows the distance law without combing.
  f32 early_gain = 0.0f;
  for (const f32 gain : send_gain_) early_gain += gain * gain;
  early_gain = std::sqrt(early_gain);
  for (std::size_t layer = 0; layer < kFieldLayers; ++layer) {
    DelayLine& left_line = predelay_line_[layer * kStereo];
    DelayLine& right_line = predelay_line_[layer * kStereo + 1];
    left_line.Write(send_l);
    right_line.Write(send_r);
    const std::size_t gap = predelay_[layer];
    const f32 gain = send_gain_[layer];
    frame.sends[layer].left =
        gain * send_air_[layer][0].Process(left_line.Read(gap));
    frame.sends[layer].right =
        gain * send_air_[layer][1].Process(right_line.Read(gap));
    if (layer == 1) {  // the middle layer's placement stands for the whole send
      frame.early.left = early_gain * frame.sends[layer].left / (gain + 1e-9f);
      frame.early.right = early_gain * frame.sends[layer].right / (gain + 1e-9f);
    }
  }
  return frame;
}

}  // namespace audiologic
