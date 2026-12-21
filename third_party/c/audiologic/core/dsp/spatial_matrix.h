// MatrixSurroundStage / MatrixSteerStage — algorithms D and E.
//
// Both decode the two-channel input through a surround matrix into a virtual
// channel bus and render that bus back to two channels. They differ in one
// thing, which is the whole history of consumer surround: the passive decoder
// applies a fixed matrix and accepts the 3 dB of separation it yields, while
// the steered one measures where the energy is and cancels the crosstalk that
// the matrix cannot avoid.
//
// The physical claim is different from every other algorithm here. The echo
// widener manufactures width, the immersive algorithm re-places width that was
// recorded, deep field synthesizes a space — these two DECODE. They assume the
// carrier holds a matrixed surround mix and recover it. On material that was
// never encoded that assumption still yields something (matrix ambience
// extraction: the difference signal is pushed back and out, dynamically on the
// steered decoder), but it is recovery of what correlation happens to be there,
// not invention, and it is sold as neither.
//
// Latency is ZERO for both: everything is time-domain, so the dry reference is
// the input itself. The surround delay is part of the effect, not pipeline
// delay — it is what places the surround behind the listener, and it sits
// inside the fusion zone where it reads as position rather than as an echo.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_MATRIX_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_MATRIX_H_

#include <cstddef>

#include "third_party/c/audiologic/core/config.h"
#include "third_party/c/audiologic/core/dsp/matrix_decode.h"
#include "third_party/c/audiologic/core/dsp/matrix_render.h"
#include "third_party/c/audiologic/core/dsp/spatial_stage.h"
#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

// MatrixSurroundStage is the passive decoder: fixed matrix, band-limited mono
// surround, antisymmetric placement. It exists as the honest baseline the
// steered decoder has to beat in identical tests, and as the setting for
// material that steering only makes restless.
class MatrixSurroundStage : public SpatialStage {
 public:
  void Configure(const ProcessorConfig& cfg) override;
  void Reset() override;
  std::size_t Latency() const override { return 0; }
  SpatialFrame Process(f32 l, f32 r) override;

  const MatrixRender& Render() const { return render_; }

 private:
  PassiveMatrix matrix_{};
  MatrixRender render_{};
};

// MatrixSteerStage is the active decoder: the same matrix, plus a dominance
// servo and crosstalk cancellation, plus stereo surrounds from the quadrature
// components and the music controls that trade separation for stability.
class MatrixSteerStage : public SpatialStage {
 public:
  void Configure(const ProcessorConfig& cfg) override;
  void Reset() override;
  std::size_t Latency() const override { return 0; }
  SpatialFrame Process(f32 l, f32 r) override;

  const SteeredMatrix& Matrix() const { return matrix_; }
  const MatrixRender& Render() const { return render_; }

 private:
  SteeredMatrix matrix_{};
  MatrixRender render_{};
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_SPATIAL_MATRIX_H_
