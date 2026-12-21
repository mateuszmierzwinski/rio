#include "third_party/c/audiologic/core/dsp/fir_design.h"

#include <cmath>

namespace audiologic {
namespace {

constexpr f64 kPi = 3.14159265358979323846;

// Sinc is the normalised sinc sin(pi x)/(pi x), with the removable point at 0.
f64 Sinc(f64 x) { return (x == 0.0) ? 1.0 : std::sin(kPi * x) / (kPi * x); }

// Blackman returns the window weight at tap n of a taps-length window.
f64 Blackman(std::size_t n, std::size_t taps) {
  const f64 m = static_cast<f64>(taps - 1);
  const f64 t = static_cast<f64>(n);
  return 0.42 - 0.5 * std::cos(2.0 * kPi * t / m) + 0.08 * std::cos(4.0 * kPi * t / m);
}

}  // namespace

FirCoeffs DeltaFir(std::size_t taps) {
  FirCoeffs c{};
  c[GroupDelay(taps)] = 1.0f;
  return c;
}

FirCoeffs WindowedSincLowpass(f32 cutoff_hz, std::size_t taps) {
  FirCoeffs c{};
  if (cutoff_hz <= 0.0f) return c;                       // no passband → zeros
  if (cutoff_hz >= kSampleRate / 2.0f) return DeltaFir(taps);  // all-pass
  const f64 fc = static_cast<f64>(cutoff_hz) / kSampleRate;    // 0..0.5
  const std::size_t center = GroupDelay(taps);
  f64 sum = 0.0;
  for (std::size_t n = 0; n < taps; ++n) {
    const f64 v =
        2.0 * fc * Sinc(2.0 * fc * (static_cast<f64>(n) - center)) * Blackman(n, taps);
    c[n] = static_cast<f32>(v);
    sum += v;
  }
  for (std::size_t n = 0; n < taps; ++n) c[n] = static_cast<f32>(c[n] / sum);  // DC=1
  return c;
}

FirCoeffs WindowedSincHighpass(f32 cutoff_hz, std::size_t taps) {
  FirCoeffs c = DeltaFir(taps);
  const FirCoeffs lp = WindowedSincLowpass(cutoff_hz, taps);
  for (std::size_t n = 0; n < taps; ++n) c[n] -= lp[n];  // spectral inversion
  return c;
}

f32 DbToLinear(f32 db) { return std::pow(10.0f, db / 20.0f); }

}  // namespace audiologic
