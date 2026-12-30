// stage_audiologic — see stage_audiologic.h. AudioLogic is Matt's, MIT
// (third_party/c/audiologic).
#include "stage_audiologic.h"

#include <cstdlib>
#include <cstring>
#include <new>

#include "effect_params.h"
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

// A knob's key (effect_params.h's) and the number of the configuration it is.
struct Knob {
  const char* key;
  audiologic::f32 audiologic::ProcessorConfig::*member;
};

using audiologic::ProcessorConfig;

constexpr Knob kKnobs[] = {
    {"wet", &ProcessorConfig::wet_dry_ratio},
    {"treble_shelf_db", &ProcessorConfig::treble_shelf_db},
    {"bass_level", &ProcessorConfig::bass_level},
    {"surround_gain", &ProcessorConfig::surround_gain},
    {"dimension", &ProcessorConfig::dimension},
    {"centre_width", &ProcessorConfig::centre_width},
    {"panorama", &ProcessorConfig::panorama},
    {"stft_expand", &ProcessorConfig::stft_expand},
    {"ambience_spread", &ProcessorConfig::ambience_spread},
    {"ambience_depth", &ProcessorConfig::ambience_depth},
    {"direct_spread", &ProcessorConfig::direct_spread},
    {"spatial_mix", &ProcessorConfig::spatial_mix},
};

// The one rate and channel count AudioLogic runs at.
constexpr uint32_t kRate = audiologic::kSampleRate;
constexpr uint32_t kChannels = 2;

struct Stage {
  audiologic::Processor processor;
  audiologic::ProcessorConfig config;
  const Named* running = nullptr;  // the algorithm, for its knobs' ranges
  bool configured = false;
};

const Knob* FindKnob(const char* key) {
  for (const Knob& k : kKnobs) {
    if (key != nullptr && std::strcmp(k.key, key) == 0) {
      return &k;
    }
  }
  return nullptr;
}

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

// The parameter of the running algorithm a knob's key names, with its range;
// nullptr when the algorithm is not offered or has no such parameter.
const effect_param* ParamOf(const Stage* s, const char* key) {
  const effect* e = effect_named(s->running->name);
  const uint32_t place = e != nullptr ? effect_param_place(e, key) : 0u;
  return e != nullptr && place < e->params ? &e->param[place] : nullptr;
}

// A knob set to a number inside its parameter's range, nothing after it.
int SetKnob(Stage* s, const char* key, const char* value) {
  const Knob* knob = FindKnob(key);
  const effect_param* param = ParamOf(s, key);
  char* end = nullptr;
  const float v = std::strtof(value, &end);
  if (knob == nullptr || param == nullptr || end == value || *end != '\0' || !effect_param_takes(param, v)) {
    return -1;
  }
  s->config.*(knob->member) = v;
  return 0;
}

int SetAlgorithm(Stage* s, const char* value) {
  const Named* n = Find(value);
  if (n == nullptr) {
    return -1;
  }
  s->running = n;
  s->config.spatial_algorithm = n->algorithm;
  return 0;
}

// A knob changes the configuration; a configured stage is rebuilt with it
// (off the real-time path, as every `set` is). A refused one changes nothing.
int Set(void* self, const char* key, const char* value) {
  Stage* s = static_cast<Stage*>(self);
  if (key == nullptr || value == nullptr) {
    return -1;
  }
  const int rc = std::strcmp(key, "algorithm") == 0 ? SetAlgorithm(s, value) : SetKnob(s, key, value);
  if (rc == 0 && s->configured) {
    s->processor.Configure(s->config);
  }
  return rc;
}

void Destroy(void* self) { delete static_cast<Stage*>(self); }

}  // namespace

extern "C" int stage_audiologic_knows(const char* algorithm) { return Find(algorithm) != nullptr; }

extern "C" int stage_audiologic_knob(const struct soundd_stage* stage, const char* key, float* value) {
  const Knob* knob = FindKnob(key);
  if (knob == nullptr || stage == nullptr || stage->set != Set) {
    return -1;
  }
  *value = static_cast<const Stage*>(stage->self)->config.*(knob->member);
  return 0;
}

extern "C" int stage_audiologic_create(const char* algorithm, struct soundd_stage* out) {
  const Named* n = Find(algorithm);
  Stage* s = n == nullptr ? nullptr : new (std::nothrow) Stage();
  if (s == nullptr) {
    return -1;
  }
  s->running = n;
  s->config.spatial_algorithm = n->algorithm;
  s->config.sample_rate_hz = static_cast<int>(kRate);
  *out = soundd_stage{"audiologic", s, Configure, Process, Latency, Set, Destroy};
  return 0;
}
