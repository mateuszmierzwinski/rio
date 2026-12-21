#include "third_party/c/audiologic/core/dsp/wola.h"

#include <cmath>

namespace audiologic {
namespace {

constexpr f32 kPi = 3.14159265358979323846f;
// 75%-overlap Hann COLA constant: 4 overlapping windows x mean 0.5 -> the
// shifted hann windows sum to exactly 2.0.
constexpr f32 kColaNorm = 1.0f / 2.0f;

// BitReverse applies the radix-2 input permutation in place.
void BitReverse(std::array<f32, kWolaSize>& re, std::array<f32, kWolaSize>& im) {
  for (std::size_t i = 1, j = 0; i < kWolaSize; ++i) {
    std::size_t bit = kWolaSize >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      f32 t = re[i]; re[i] = re[j]; re[j] = t;
      t = im[i]; im[i] = im[j]; im[j] = t;
    }
  }
}

}  // namespace

void WolaEngine::Configure() {
  for (std::size_t n = 0; n < kWolaSize; ++n) {  // sqrt-Hann (WOLA pair)
    const f32 hann = 0.5f - 0.5f * std::cos(2.0f * kPi * n / kWolaSize);
    window_[n] = std::sqrt(hann);
  }
  for (std::size_t j = 0; j < kWolaSize / 2; ++j) {
    const f32 ang = -2.0f * kPi * static_cast<f32>(j) / kWolaSize;
    tw_re_[j] = std::cos(ang);
    tw_im_[j] = std::sin(ang);
  }
  Reset();
}

void WolaEngine::Reset() {
  in_l_.fill(0.0f);
  in_r_.fill(0.0f);
  acc_l_.fill(0.0f);
  acc_r_.fill(0.0f);
  wpos_ = 0;
  rpos_ = 0;
  hop_count_ = 0;
}

StereoSample WolaEngine::Process(f32 l, f32 r, SpectrumTransform& transform) {
  in_l_[wpos_] = l;
  in_r_[wpos_] = r;
  wpos_ = (wpos_ + 1) & (kWolaSize - 1);
  const StereoSample out{acc_l_[rpos_], acc_r_[rpos_]};
  acc_l_[rpos_] = 0.0f;
  acc_r_[rpos_] = 0.0f;
  rpos_ = (rpos_ + 1) & (2 * kWolaSize - 1);
  if (++hop_count_ == kWolaHop) {
    hop_count_ = 0;
    ProcessFrame(transform);
  }
  return out;
}

void WolaEngine::Analyse(f32 l, f32 r, SpectrumTransform& transform) {
  in_l_[wpos_] = l;
  in_r_[wpos_] = r;
  wpos_ = (wpos_ + 1) & (kWolaSize - 1);
  if (++hop_count_ == kWolaHop) {
    hop_count_ = 0;
    AnalyseFrame(transform);
  }
}

void WolaEngine::AnalyseFrame(SpectrumTransform& transform) {
  LoadFrame();
  Fft(spec_.lre, spec_.lim, false);
  Fft(spec_.rre, spec_.rim, false);
  transform.Apply(spec_);  // the caller reads; anything it writes is discarded
}

void WolaEngine::ProcessFrame(SpectrumTransform& transform) {
  LoadFrame();
  Fft(spec_.lre, spec_.lim, false);
  Fft(spec_.rre, spec_.rim, false);
  transform.Apply(spec_);
  Fft(spec_.lre, spec_.lim, true);
  Fft(spec_.rre, spec_.rim, true);
  Synthesize();
}

void WolaEngine::LoadFrame() {
  // The input ring holds the last kWolaSize samples, oldest at wpos_.
  for (std::size_t j = 0; j < kWolaSize; ++j) {
    const std::size_t src = (wpos_ + j) & (kWolaSize - 1);
    spec_.lre[j] = in_l_[src] * window_[j];
    spec_.lim[j] = 0.0f;
    spec_.rre[j] = in_r_[src] * window_[j];
    spec_.rim[j] = 0.0f;
  }
}

void WolaEngine::Synthesize() {
  // Windowed overlap-add into the accumulator: the frame spans output times
  // [t+1, t+kWolaSize] relative to the sample just consumed -> slots start at
  // rpos_ (already advanced past time t).
  for (std::size_t j = 0; j < kWolaSize; ++j) {
    const std::size_t dst = (rpos_ + j) & (2 * kWolaSize - 1);
    const f32 w = window_[j] * kColaNorm;
    acc_l_[dst] += spec_.lre[j] * w;
    acc_r_[dst] += spec_.rre[j] * w;
  }
}

void WolaEngine::Fft(std::array<f32, kWolaSize>& re,
                     std::array<f32, kWolaSize>& im, bool inverse) const {
  BitReverse(re, im);
  for (std::size_t len = 2; len <= kWolaSize; len <<= 1) {
    const std::size_t step = kWolaSize / len;
    for (std::size_t i = 0; i < kWolaSize; i += len) {
      for (std::size_t k = 0; k < len / 2; ++k) {
        const std::size_t t = k * step;
        const f32 wr = tw_re_[t];
        const f32 wi = inverse ? -tw_im_[t] : tw_im_[t];
        const std::size_t u = i + k, v = i + k + len / 2;
        const f32 xr = re[v] * wr - im[v] * wi;
        const f32 xi = re[v] * wi + im[v] * wr;
        re[v] = re[u] - xr; im[v] = im[u] - xi;
        re[u] += xr; im[u] += xi;
      }
    }
  }
  if (!inverse) return;
  constexpr f32 inv_n = 1.0f / kWolaSize;
  for (std::size_t i = 0; i < kWolaSize; ++i) {
    re[i] *= inv_n;
    im[i] *= inv_n;
  }
}

}  // namespace audiologic
