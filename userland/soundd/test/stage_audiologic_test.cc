// AudioLogic as a stage: every algorithm builds and runs at 48 kHz stereo,
// nothing else is taken, and what comes out is finite and bounded.
#include "stage_audiologic.h"

#include <cmath>
#include <cstdio>
#include <vector>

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

}  // namespace

int main() {
  EveryAlgorithmRuns();
  OnlyItsRateAndChannels();
  KnobsAreCheckedAndNamesKnown();
  return failures != 0;
}
