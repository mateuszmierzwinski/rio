#include "third_party/c/audiologic/core/dsp/spatial_matrix.h"

namespace audiologic {

void MatrixSurroundStage::Configure(const ProcessorConfig& cfg) {
  matrix_.Configure();
  render_.Configure(cfg, /*stereo_rear=*/false);
}

void MatrixSurroundStage::Reset() {
  matrix_.Reset();
  render_.Reset();
}

SpatialFrame MatrixSurroundStage::Process(f32 l, f32 r) {
  const MatrixBus bus = matrix_.Decode(l, r);
  return SpatialFrame{render_.Render(bus), StereoSample{l, r}};
}

void MatrixSteerStage::Configure(const ProcessorConfig& cfg) {
  matrix_.Configure(cfg);
  render_.Configure(cfg, /*stereo_rear=*/true);
}

void MatrixSteerStage::Reset() {
  matrix_.Reset();
  render_.Reset();
}

SpatialFrame MatrixSteerStage::Process(f32 l, f32 r) {
  const MatrixBus bus = matrix_.Decode(l, r);
  return SpatialFrame{render_.Render(bus), StereoSample{l, r}};
}

}  // namespace audiologic
