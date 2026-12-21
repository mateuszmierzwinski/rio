// Second-order IIR biquad (transposed Direct Form II). Used for the 10 Hz
// output high-pass (DC block) and the output high-shelf (treble "crispness"
// lift) — places where an IIR's minimal group delay is preferable. Process
// allocates nothing and is RT-safe. Built with _IIR_COPTS: NO -ffast-math on
// the feedback recurrence.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_BIQUAD_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_BIQUAD_H_

#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

class Biquad {
 public:
  // SetButterworthHighpass configures a 2nd-order Butterworth high-pass at
  // cutoff_hz (Q = 1/sqrt(2), RBJ cookbook). Non-RT.
  void SetButterworthHighpass(f32 cutoff_hz);

  // SetHighShelf configures an RBJ high-shelf (slope S = 1): gain_db applied
  // above corner_hz, unity below — the output "crispness" control. Non-RT.
  void SetHighShelf(f32 corner_hz, f32 gain_db);

  // SetHighpass / SetLowpass configure an RBJ high/low pass at `cutoff_hz` with
  // an explicit Q, so a Butterworth cascade of any order can be built from
  // sections (the surround bandlimit is 4th order: two sections per end).
  void SetHighpass(f32 cutoff_hz, f32 q);
  void SetLowpass(f32 cutoff_hz, f32 q);

  // MagnitudeAt returns |H(f)| for the configured coefficients. Non-RT — it is
  // for Configure-time normalisation and for tests, never the audio thread.
  f32 MagnitudeAt(f32 hz) const;

  // SetLowShelf configures a low shelf: gain_db below corner_hz, unity above.
  // A negative gain is the bass trim; 0 dB is a flat, unity response.
  void SetLowShelf(f32 corner_hz, f32 gain_db);

  // SetPeaking configures a bell of `gain_db` at `centre_hz`, `width_octaves`
  // wide. Used for the rear-ness colour of the synthesized field, which is a
  // sum of three such bells (DEEP_FIELD.md §4.3).
  void SetPeaking(f32 centre_hz, f32 gain_db, f32 width_octaves);

  // Reset clears the filter state.
  void Reset();

  // Process filters one sample. RT-safe.
  f32 Process(f32 x);

 private:
  f32 b0_ = 1.0f, b1_ = 0.0f, b2_ = 0.0f;
  f32 a1_ = 0.0f, a2_ = 0.0f;
  f32 z1_ = 0.0f, z2_ = 0.0f;
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_BIQUAD_H_
