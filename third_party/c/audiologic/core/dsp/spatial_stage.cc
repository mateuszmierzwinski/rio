#include "third_party/c/audiologic/core/dsp/spatial_stage.h"

#include "third_party/c/audiologic/core/dsp/spatial_echo.h"
#include "third_party/c/audiologic/core/dsp/spatial_deepfield.h"
#include "third_party/c/audiologic/core/dsp/spatial_experimental.h"
#include "third_party/c/audiologic/core/dsp/spatial_matrix.h"
#include "third_party/c/audiologic/core/dsp/spatial_spectralx.h"

namespace audiologic {

std::unique_ptr<SpatialStage> MakeSpatialStage(SpatialAlgorithm algorithm) {
  switch (algorithm) {
    case SpatialAlgorithm::kExperimental:
      return std::make_unique<ExperimentalStage>();
    case SpatialAlgorithm::kDeepField:
      return std::make_unique<DeepFieldStage>();
    case SpatialAlgorithm::kMatrixSurround:
      return std::make_unique<MatrixSurroundStage>();
    case SpatialAlgorithm::kMatrixSteer:
      return std::make_unique<MatrixSteerStage>();
    case SpatialAlgorithm::kSpectralX:
      return std::make_unique<SpectralXStage>();
    case SpatialAlgorithm::kEchoWidener:
      break;
  }
  return std::make_unique<EchoWidenerStage>();  // the default is the fallback
}

}  // namespace audiologic
