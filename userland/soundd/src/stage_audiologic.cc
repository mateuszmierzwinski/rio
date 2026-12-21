// stage_audiologic — see stage_audiologic.h. AudioLogic is Matt's, MIT
// (third_party/c/audiologic).
#include "stage_audiologic.h"

#include <cstdlib>
#include <cstring>
#include <new>

#include "third_party/c/audiologic/core/config.h"
#include "third_party/c/audiologic/core/dsp/processor.h"

namespace {

using audiologic::SpatialAlgorithm;

struct Named {
  const char* name;
  SpatialAlgorithm algorithm;
};

constexpr Named kAlgorithms[] = {
    {"matrix_surround", SpatialAlgorithm::kMatrixSurround},
    {"matrix_steer", SpatialAlgorithm::kMatrixSteer},
    {"echo_widener", SpatialAlgorithm::kEchoWidener},
    {"experimental", SpatialAlgorithm::kExperimental},
    {"deep_field", SpatialAlgorithm::kDeepField},
    {"spectralx", SpatialAlgorithm::kSpectralX},
};

// The one rate and channel count AudioLogic runs at.
constexpr uint32_t kRate = audiologic::kSampleRate;
constexpr uint32_t kChannels = 2;

struct Stage {
  audiologic::Processor processor;
  audiologic::ProcessorConfig config;
  bool configured = false;
};

const Named* Find(const char* name) {
  for (const Named& n : kAlgorithms) {
    if (name != nullptr && std::strcmp(n.name, name) == 0) {
      return &n;
    }
  }
  return nullptr;
}

int Configure(void* self, uint32_t rate, uint32_t channels) {
  Stage* s = static_cast<Stage*>(self);
  if (rate != kRate || channels != kChannels) {
    s->configured = false;
    return -1;
  }
  s->processor.Configure(s->config);
  s->configured = true;
  return 0;
}

void Process(void* self, float* interleaved, uint32_t frames) {
  Stage* s = static_cast<Stage*>(self);
  if (s->configured) {
    s->processor.ProcessBlock(interleaved, frames, kChannels);
  }
}

uint32_t Latency(const void* self) {
  const Stage* s = static_cast<const Stage*>(self);
  return s->configured ? static_cast<uint32_t>(s->processor.Latency()) : 0u;
}

// "wet": a number in 0..1, nothing after it.
int SetWet(Stage* s, const char* value) {
  char* end = nullptr;
  float v = std::strtof(value, &end);
  if (end == value || *end != '\0' || !(v >= 0.0f && v <= 1.0f)) {
    return -1;
  }
  s->config.wet_dry_ratio = v;
  return 0;
}

// A knob changes the configuration; a configured stage is rebuilt with it
// (off the real-time path, as every `set` is).
int Set(void* self, const char* key, const char* value) {
  Stage* s = static_cast<Stage*>(self);
  int rc = -1;
  if (value != nullptr && std::strcmp(key, "algorithm") == 0 && Find(value) != nullptr) {
    s->config.spatial_algorithm = Find(value)->algorithm;
    rc = 0;
  } else if (value != nullptr && std::strcmp(key, "wet") == 0) {
    rc = SetWet(s, value);
  }
  if (rc == 0 && s->configured) {
    s->processor.Configure(s->config);
  }
  return rc;
}

void Destroy(void* self) { delete static_cast<Stage*>(self); }

}  // namespace

extern "C" int stage_audiologic_knows(const char* algorithm) { return Find(algorithm) != nullptr; }

extern "C" int stage_audiologic_create(const char* algorithm, struct soundd_stage* out) {
  const Named* n = Find(algorithm);
  Stage* s = n == nullptr ? nullptr : new (std::nothrow) Stage();
  if (s == nullptr) {
    return -1;
  }
  s->config.spatial_algorithm = n->algorithm;
  s->config.sample_rate_hz = static_cast<int>(kRate);
  *out = soundd_stage{"audiologic", s, Configure, Process, Latency, Set, Destroy};
  return 0;
}
