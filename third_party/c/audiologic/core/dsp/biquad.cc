#include "third_party/c/audiologic/core/dsp/biquad.h"

#include <cmath>

namespace audiologic {
namespace {

constexpr f32 kPi = 3.14159265358979323846f;
// Butterworth Q for a single 2nd-order section: 1/sqrt(2).
constexpr f32 kButterworthQ = 0.70710678f;

}  // namespace

void Biquad::SetButterworthHighpass(f32 cutoff_hz) {
  SetHighpass(cutoff_hz, kButterworthQ);
}

void Biquad::SetHighpass(f32 cutoff_hz, f32 q) {
  const f32 w0 = 2.0f * kPi * cutoff_hz / kSampleRate;
  const f32 cos_w0 = std::cos(w0);
  const f32 alpha = std::sin(w0) / (2.0f * q);
  const f32 a0 = 1.0f + alpha;
  b0_ = (1.0f + cos_w0) / 2.0f / a0;
  b1_ = -(1.0f + cos_w0) / a0;
  b2_ = (1.0f + cos_w0) / 2.0f / a0;
  a1_ = -2.0f * cos_w0 / a0;
  a2_ = (1.0f - alpha) / a0;
  Reset();
}

void Biquad::SetLowpass(f32 cutoff_hz, f32 q) {
  const f32 w0 = 2.0f * kPi * cutoff_hz / kSampleRate;
  const f32 cos_w0 = std::cos(w0);
  const f32 alpha = std::sin(w0) / (2.0f * q);
  const f32 a0 = 1.0f + alpha;
  b0_ = (1.0f - cos_w0) / 2.0f / a0;
  b1_ = (1.0f - cos_w0) / a0;
  b2_ = (1.0f - cos_w0) / 2.0f / a0;
  a1_ = -2.0f * cos_w0 / a0;
  a2_ = (1.0f - alpha) / a0;
  Reset();
}

// MagnitudeAt evaluates |H(e^{jw})| directly from the difference-equation
// coefficients, so it cannot drift from what Process actually runs.
f32 Biquad::MagnitudeAt(f32 hz) const {
  const f64 w = 2.0 * static_cast<f64>(kPi) * hz / kSampleRate;
  const f64 cos1 = std::cos(w), sin1 = std::sin(w);
  const f64 cos2 = std::cos(2.0 * w), sin2 = std::sin(2.0 * w);
  const f64 num_re = b0_ + b1_ * cos1 + b2_ * cos2;
  const f64 num_im = -(b1_ * sin1 + b2_ * sin2);
  const f64 den_re = 1.0 + a1_ * cos1 + a2_ * cos2;
  const f64 den_im = -(a1_ * sin1 + a2_ * sin2);
  const f64 num = std::sqrt(num_re * num_re + num_im * num_im);
  const f64 den = std::sqrt(den_re * den_re + den_im * den_im);
  return static_cast<f32>(den > 0.0 ? num / den : 0.0);
}

void Biquad::SetHighShelf(f32 corner_hz, f32 gain_db) {
  // RBJ audio-EQ cookbook high shelf, slope S = 1.
  const f32 amp = std::pow(10.0f, gain_db / 40.0f);
  const f32 w0 = 2.0f * kPi * corner_hz / kSampleRate;
  const f32 cw = std::cos(w0);
  const f32 alpha = std::sin(w0) / 2.0f * std::sqrt(2.0f);
  const f32 sq = 2.0f * std::sqrt(amp) * alpha;
  const f32 a0 = (amp + 1.0f) - (amp - 1.0f) * cw + sq;
  b0_ = amp * ((amp + 1.0f) + (amp - 1.0f) * cw + sq) / a0;
  b1_ = -2.0f * amp * ((amp - 1.0f) + (amp + 1.0f) * cw) / a0;
  b2_ = amp * ((amp + 1.0f) + (amp - 1.0f) * cw - sq) / a0;
  a1_ = 2.0f * ((amp - 1.0f) - (amp + 1.0f) * cw) / a0;
  a2_ = ((amp + 1.0f) - (amp - 1.0f) * cw - sq) / a0;
  Reset();
}

void Biquad::SetLowShelf(f32 corner_hz, f32 gain_db) {
  // RBJ audio-EQ cookbook low shelf, slope S = 1 — the high shelf's mirror, so
  // the two tone controls have the same shape and the same behaviour at 0 dB.
  const f32 amp = std::pow(10.0f, gain_db / 40.0f);
  const f32 w0 = 2.0f * kPi * corner_hz / kSampleRate;
  const f32 cw = std::cos(w0);
  const f32 alpha = std::sin(w0) / 2.0f * std::sqrt(2.0f);
  const f32 sq = 2.0f * std::sqrt(amp) * alpha;
  const f32 a0 = (amp + 1.0f) + (amp - 1.0f) * cw + sq;
  b0_ = amp * ((amp + 1.0f) - (amp - 1.0f) * cw + sq) / a0;
  b1_ = 2.0f * amp * ((amp - 1.0f) - (amp + 1.0f) * cw) / a0;
  b2_ = amp * ((amp + 1.0f) - (amp - 1.0f) * cw - sq) / a0;
  a1_ = -2.0f * ((amp - 1.0f) + (amp + 1.0f) * cw) / a0;
  a2_ = ((amp + 1.0f) + (amp - 1.0f) * cw - sq) / a0;
  Reset();
}

void Biquad::Reset() {
  z1_ = 0.0f;
  z2_ = 0.0f;
}

f32 Biquad::Process(f32 x) {
  const f32 y = b0_ * x + z1_;
  z1_ = b1_ * x - a1_ * y + z2_;
  z2_ = b2_ * x - a2_ * y;
  return y;
}

void Biquad::SetPeaking(f32 centre_hz, f32 gain_db, f32 width_octaves) {
  // RBJ peaking EQ. Q follows from the bandwidth in octaves, which is how the
  // curve is specified perceptually.
  const f32 amplitude = std::pow(10.0f, gain_db / 40.0f);
  const f32 w0 = 2.0f * kPi * centre_hz / kSampleRate;
  const f32 bandwidth = std::pow(2.0f, width_octaves);
  const f32 q = std::sqrt(bandwidth) / (bandwidth - 1.0f);
  const f32 alpha = std::sin(w0) / (2.0f * q);
  const f32 cos_w0 = std::cos(w0);
  const f32 a0 = 1.0f + alpha / amplitude;
  b0_ = (1.0f + alpha * amplitude) / a0;
  b1_ = (-2.0f * cos_w0) / a0;
  b2_ = (1.0f - alpha * amplitude) / a0;
  a1_ = (-2.0f * cos_w0) / a0;
  a2_ = (1.0f - alpha / amplitude) / a0;
}

}  // namespace audiologic