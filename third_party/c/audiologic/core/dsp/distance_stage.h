// DistanceStage — the direct-path and send laws of `deep_field`
// (DEEP_FIELD.md §3). It turns one input frame into the distance-processed
// direct sound plus three layered sends for the field synthesizer.
//
// Distance is not a level control. The ear reads it from four cues, and this
// stage produces three of them (the fourth, envelopment, is the field's own):
//
//   * direct/reverberant ratio — the direct sound falls as 1/d while the send
//     falls only as d^-0.35. That SLIPPAGE is the distance percept; a knob that
//     scaled both equally would just be a volume control.
//   * air absorption — a one-pole tilt whose corner falls with distance, on the
//     sends always and on the direct path in proportion to `air`.
//   * onset gap — the near layer arrives well after the direct sound, the far
//     layer almost with it. That inversion is what the ear expects: a distant
//     source and its space arrive together, a near one does not.
//
// Three layers rather than one so the field has depth gradations instead of a
// single wet blob, and so the far layer can drive the longest-decaying lines.
//
// At distance = 1 every law collapses to identity by construction, not by a
// branch: the gain is 1, the air blend is 0, and the send gains carry only the
// field level. FEEDBACK PATH (one-pole filters): compiled strictly.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_DISTANCE_STAGE_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_DISTANCE_STAGE_H_

#include <array>

#include "third_party/c/audiologic/core/config.h"
#include "third_party/c/audiologic/core/dsp/delay_line.h"
#include "third_party/c/audiologic/core/dsp/field_synth.h"
#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

// DistanceFrame is one sample's worth of every path.
//
// `early` is a SINGLE copy of the send for the diffuser that reaches the ears
// directly. It is not the sum of the three layer sends: those are the same signal
// at three different predelays, and summing them combs a periodic source — the
// field's energy then rises and falls with distance instead of rising with it
// (measured 21.9, 57.3, 48.5, 283 at distances 1, 2, 4, 8). The layered structure
// is what the network is for; the direct-to-ears path only needs density.
struct DistanceFrame {
  StereoSample direct;
  FieldSends sends;
  FieldSend early;
};

class DistanceStage {
 public:
  // Configure resolves the laws for `distance`, the air strength and the field
  // level in dB (a level at or below kFieldSilenceDb mutes the sends). Non-RT.
  void Configure(f32 distance, f32 air, f32 field_level_db);

  // Reset clears the predelays and the air filters.
  void Reset();

  // Process runs one input frame. `send_l`/`send_r` feed the field and may be a
  // gated copy of the input (see CoherenceGate); the direct path always uses the
  // input itself, so gating the field can never colour the source.
  DistanceFrame Process(f32 l, f32 r, f32 send_l, f32 send_r);

  // PredelaySamples exposes a layer's onset gap (testing).
  std::size_t PredelaySamples(std::size_t layer) const { return predelay_[layer]; }

 private:
  // OnePole is the air-absorption filter: a single lowpass whose corner falls
  // with distance. One per channel per layer, plus one pair for the direct path.
  struct OnePole {
    f32 a = 1.0f;
    f32 state = 0.0f;
    f32 Process(f32 x) {
      state += a * (x - state);
      return state;
    }
  };

  std::array<std::array<OnePole, kStereo>, kFieldLayers> send_air_{};
  std::array<OnePole, kStereo> direct_air_{};
  std::array<DelayLine, kFieldLayers * kStereo> predelay_line_{};
  std::array<std::size_t, kFieldLayers> predelay_{};
  std::array<f32, kFieldLayers> send_gain_{};
  f32 direct_gain_ = 1.0f;
  f32 air_blend_ = 0.0f;  // 0 = the direct path is untouched
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_DISTANCE_STAGE_H_
