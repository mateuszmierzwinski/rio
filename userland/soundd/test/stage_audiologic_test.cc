// AudioLogic as a stage: every algorithm builds and runs at 48 kHz stereo,
// nothing else is taken, and what comes out is finite and bounded.
#include "stage_audiologic.h"

#include <cmath>
#include <cstring>
#include <cstdio>
#include <vector>

#include "effect_params.h"

namespace {

int failures = 0;

void Check(bool ok, const char* what) {
  if (!ok) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    failures++;
  }
}

// A second of a moving stereo signal through the stage; true when every
// sample is finite and within the limiter's reach.
bool RunsClean(soundd_stage& s) {
  std::vector<float> buf(2 * 256);
  for (int block = 0; block < 48000 / 256; block++) {
    for (int i = 0; i < 256; i++) {
      double t = (block * 256 + i) / 48000.0;
      buf[2 * i] = static_cast<float>(0.4 * std::sin(2 * M_PI * 440 * t));
      buf[2 * i + 1] = static_cast<float>(0.3 * std::sin(2 * M_PI * 660 * t + t));
    }
    s.process(s.self, buf.data(), 256);
    for (float v : buf) {
      if (!std::isfinite(v) || std::fabs(v) > 1.5f) {
        return false;
      }
    }
  }
  return true;
}

void EveryAlgorithmRuns() {
  for (const char* name : {"matrix_surround", "matrix_steer", "echo_widener", "experimental", "deep_field", "spectralx"}) {
    soundd_stage s{};
    Check(stage_audiologic_knows(name) && stage_audiologic_create(name, &s) == 0, name);
    Check(s.configure(s.self, 48000, 2) == 0, "configures at 48 kHz stereo");
    Check(RunsClean(s), name);
    s.destroy(s.self);
  }
}

void OnlyItsRateAndChannels() {
  soundd_stage s{};
  Check(stage_audiologic_create("matrix_surround", &s) == 0, "create");
  Check(s.configure(s.self, 44100, 2) == -1, "44.1 kHz refused");
  Check(s.configure(s.self, 48000, 1) == -1, "mono refused");
  Check(s.configure(s.self, 48000, 6) == -1, "six channels refused");
  Check(s.latency(s.self) == 0, "no latency while unconfigured");
  s.destroy(s.self);
}

void KnobsAreCheckedAndNamesKnown() {
  soundd_stage s{};
  Check(stage_audiologic_create("nosuch", &s) == -1 && !stage_audiologic_knows("nosuch"), "unknown name");
  Check(stage_audiologic_create(nullptr, &s) == -1, "no name");
  Check(stage_audiologic_create("matrix_steer", &s) == 0 && s.configure(s.self, 48000, 2) == 0, "create");
  Check(s.set(s.self, "algorithm", "echo_widener") == 0 && s.latency(s.self) == 1024, "rebuilt as echo_widener");
  Check(s.set(s.self, "algorithm", "nosuch") == -1, "unknown algorithm refused");
  Check(s.set(s.self, "wet", "0.5") == 0 && s.set(s.self, "wet", "1.5") == -1, "wet range");
  Check(s.set(s.self, "wet", "0.5x") == -1 && s.set(s.self, "wet", "") == -1 && s.set(s.self, "wet", "nan") == -1,
        "wet garbage");
  Check(s.set(s.self, "nosuch", "1") == -1 && s.set(s.self, "wet", nullptr) == -1, "unknown knob");
  Check(RunsClean(s), "runs after its knobs changed");
  s.destroy(s.self);
}

// The table's keys are the stage's knobs, and its defaults AudioLogic's own
// (config.h): what Settings shows before anything is set is what plays.
void EveryOfferedParameterIsAKnobAtItsDefault() {
  for (uint32_t i = 1; i < effects_offered(); i++) {
    const effect* e = effect_at(i);
    soundd_stage s{};
    Check(stage_audiologic_create(e->key, &s) == 0, e->key);
    for (uint32_t k = 0; k < e->params; k++) {
      float now = -99.0f;
      Check(stage_audiologic_knob(&s, e->param[k].key, &now) == 0 && now == e->param[k].def, e->param[k].key);
    }
    s.destroy(s.self);
  }
}

// A value inside the range reaches the configuration the processor is built
// with; one outside it, or no number, is refused and changes nothing.
void AKnobIsSetWithinItsRangeOnly() {
  const effect* e = effect_named("matrix_steer");
  soundd_stage s{};
  char text[EFFECT_TEXT_ROOM];
  Check(stage_audiologic_create(e->key, &s) == 0 && s.configure(s.self, 48000, 2) == 0, "create");
  for (uint32_t k = 0; k < e->params; k++) {
    const effect_param& p = e->param[k];
    float now = 0.0f;
    effect_param_knob_text(effect_param_at_level(&p, 80), text);
    Check(s.set(s.self, p.key, text) == 0, p.key);
    Check(stage_audiologic_knob(&s, p.key, &now) == 0 && now == effect_param_at_level(&p, 80), "the value arrived");
    effect_param_knob_text(p.max + 0.5f, text);
    Check(s.set(s.self, p.key, text) == -1 && s.set(s.self, p.key, "inf") == -1 && s.set(s.self, p.key, "") == -1, "refused");
    Check(stage_audiologic_knob(&s, p.key, &now) == 0 && now == effect_param_at_level(&p, 80), "and nothing changed");
  }
  Check(RunsClean(s), "runs with every knob moved");
  s.destroy(s.self);
}

void AKnobOfAnotherAlgorithmIsRefused() {
  soundd_stage s{}, gain{};
  float now = 0.0f;
  Check(stage_audiologic_create("matrix_surround", &s) == 0, "create");
  Check(s.set(s.self, "spatial_mix", "0.5") == -1 && s.set(s.self, "panorama", "0.5") == -1, "not matrix_surround's");
  Check(s.set(s.self, "algorithm", "spectralx") == 0 && s.set(s.self, "spatial_mix", "0.5") == 0, "spectralx's, once it runs");
  Check(s.set(s.self, nullptr, "1") == -1, "no key");
  Check(stage_audiologic_knob(&s, "nosuch", &now) == -1 && stage_audiologic_knob(&gain, "wet", &now) == -1 &&
            stage_audiologic_knob(nullptr, "wet", &now) == -1,
        "no such knob, not this stage");
  s.destroy(s.self);
  Check(stage_audiologic_create("deep_field", &s) == 0 && s.set(s.self, "wet", "0.5") == -1, "deep_field runs, without knobs");
  s.destroy(s.self);
}

// A second of the test signal through the stage, as it comes out.
std::vector<float> Played(soundd_stage& s) {
  std::vector<float> all, buf(2 * 256);
  for (int block = 0; block < 48000 / 256; block++) {
    for (int i = 0; i < 256; i++) {
      double t = (block * 256 + i) / 48000.0;
      buf[2 * i] = static_cast<float>(0.4 * std::sin(2 * M_PI * 440 * t));
      buf[2 * i + 1] = static_cast<float>(0.3 * std::sin(2 * M_PI * 660 * t + t));
    }
    s.process(s.self, buf.data(), 256);
    all.insert(all.end(), buf.begin(), buf.end());
  }
  return all;
}

// Each offered parameter is one its algorithm reads: moved from its default,
// what the stage plays is another signal.
void EveryOfferedParameterChangesWhatIsPlayed() {
  for (uint32_t i = 1; i < effects_offered(); i++) {
    const effect* e = effect_at(i);
    for (uint32_t k = 0; k < e->params; k++) {
      const effect_param& p = e->param[k];
      soundd_stage s{};
      char text[EFFECT_TEXT_ROOM];
      Check(stage_audiologic_create(e->key, &s) == 0 && s.configure(s.self, 48000, 2) == 0, "create");
      const std::vector<float> before = Played(s);
      effect_param_knob_text(p.def == p.max ? p.min : p.max, text);
      Check(s.set(s.self, p.key, text) == 0, p.key);
      if (Played(s) == before) {
        std::fprintf(stderr, "FAIL: %s %s changes nothing that is played\n", e->key, p.key);
        failures++;
      }
      s.destroy(s.self);
    }
  }
}

}  // namespace

int main() {
  EveryOfferedParameterIsAKnobAtItsDefault();
  AKnobIsSetWithinItsRangeOnly();
  AKnobOfAnotherAlgorithmIsRefused();
  EveryOfferedParameterChangesWhatIsPlayed();
  EveryAlgorithmRuns();
  OnlyItsRateAndChannels();
  KnobsAreCheckedAndNamesKnown();
  return failures != 0;
}
