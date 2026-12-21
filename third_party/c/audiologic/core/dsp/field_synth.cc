#include "third_party/c/audiologic/core/dsp/field_synth.h"

#include <cmath>

namespace audiologic {
namespace {

// Prime, hence pairwise co-prime: no common period, so no flutter echo.
// 22.9 to 72.3 ms at 48 kHz.
constexpr std::array<std::size_t, kFdnLines> kFdnLen{1097, 1327, 1571, 1949,
                                                     2311, 2677, 3079, 3469};

// Orthogonal sign vectors: two mixes of the same eight lines whose mutual
// correlation is near zero, which is what makes the field's two ears
// independent without a second FDN.
constexpr std::array<f32, kFdnLines> kTapL{1, -1, 1, -1, 1, -1, 1, -1};
constexpr std::array<f32, kFdnLines> kTapR{1, 1, -1, -1, 1, 1, -1, -1};

// Which lines each distance layer leans on. Every layer reaches every line —
// see BuildInjection — but the far layer is weighted toward the longest ones, so
// distant energy lingers longest (DEEP_FIELD.md §3).
constexpr std::array<std::size_t, kFieldLayers> kLayerFirstLine{0, 2, 5};
constexpr std::array<std::size_t, kFieldLayers> kLayerLineCount{3, 4, 3};
constexpr f32 kLayerBias = 1.7f;

// The FDN's output cannot begin until its shortest line has elapsed — 22.9 ms of
// silence, exactly where DEEP_FIELD.md §1.1 demands the greatest density. The
// diffuser's own output therefore reaches the ears directly as well: that is what
// makes the field dense from the first millisecond instead of starting with a
// slapback.
constexpr f32 kEarlyMix = 0.75f;

// In-loop diffusion: one Schroeder allpass per line, prime lengths again so they
// share no period with the delays or with each other. Unity magnitude, so the
// decay design is untouched; the echo density multiplies every pass.
// Three allpasses per line, primes chosen incommensurate with the delay lengths
// and with each other. One per line measured worse than three (0.31 against
// 0.26): a single allpass is one echo train, and it takes a cascade before the
// trains convolve into anything resembling density.
constexpr std::array<std::array<std::size_t, 3>, kFdnLines> kAllpassLen{{
    {149, 379, 577}, {211, 401, 601}, {283, 419, 619}, {353, 439, 641},
    {167, 457, 659}, {193, 467, 673}, {229, 487, 691}, {241, 523, 709}}};
constexpr f32 kAllpassGain = 0.5f;
constexpr f32 kAllpassLoopShare = 0.2f;

// Delay modulation, on the two longest lines only. Depth in samples, rate in Hz;
// the two rates are deliberately unrelated so the lines never move together.
constexpr f32 kModDepth = 2.0f;
constexpr std::array<f32, kFdnLines> kModRateHz{0.0f, 0.0f, 0.0f, 0.0f,
                                                 0.0f, 0.0f, 0.31f, 0.67f};
constexpr f32 kTwoPi = 6.28318530717958647692f;



// Balance servo: a slow envelope per ear per band and a bounded trim. Slow
// because the field's balance is a long-term property — correcting it quickly
// would follow the music instead.
constexpr f32 kBalanceEma = 0.0002f;   // ~100 ms
constexpr f32 kBalanceSlew = 0.0005f;
constexpr f32 kMaxBalanceTrim = 1.4f;  // +/- 3 dB

// The rear-ness colour: the same HRTF-derived front-to-back difference the
// immersive algorithm uses, as three bells (centre Hz, dB, width in octaves).
struct ColourBell {
  f32 hz;
  f32 db;
  f32 width;
};
constexpr std::array<ColourBell, 3> kColour{{{4500.0f, -2.5f, 0.9f},
                                             {9000.0f, -1.5f, 0.5f},
                                             {700.0f, 1.0f, 1.0f}}};

// Playback profiles (M4). Speakers keep a gentler side component and a lighter
// colour: acoustic crosstalk already widens out-of-phase content, and a strong
// anti-phase field destabilises the image and the sweet spot.
struct FieldProfile {
  f32 side_scale;
  f32 rear_scale;
};
constexpr FieldProfile kSpeakerProfile{0.85f, 0.6f};
constexpr FieldProfile kHeadphoneProfile{1.0f, 1.0f};

// Treble decays this fraction of the low-frequency T60 — the statistic of a
// large real space, and what keeps a long setting from sounding metallic.
constexpr f32 kHfRatio = 0.35f;

// The field's mid component. Load-bearing rather than a taste setting: a
// side-only field cancels completely on a mono sum.
//
// DEEP_FIELD.md §4.3 specifies 0.45 and asserts it keeps >= 30% of the field's
// power in mono, but those two do not agree: at the widest setting the surviving
// fraction is m^2/(m^2 + envelopment^2), which for m = 0.45 is 17%. Satisfying
// the invariant — the part the specification calls hard — needs m >= 0.655.
constexpr f32 kFieldMid = 0.68f;

// One tap count per sequence, all different and none a multiple of another, so no
// two sequences share a grid period. The lowest, 61 taps over 30 ms, is still
// above the 2000 events/s the constraint asks for.
constexpr std::array<std::size_t, 2 * kVelvetSequences> kVelvetCount{
    61, 67, 71, 73, 79, 83, 89, 91, 95, 63, 69, 77};

// Energy normalisation: a sum of n uncorrelated unit taps grows as sqrt(n).
const f32 kTapNorm = 1.0f / std::sqrt(static_cast<f32>(kFdnLines));

// Householder: A = I - (2/N)*ones*ones^T, applied as one sum and a subtraction.
constexpr f32 kHouseholder = 2.0f / static_cast<f32>(kFdnLines);

// Below this a float is heading for denormal territory, where some CPUs stall
// for hundreds of cycles. A long decay spends most of its life there.
constexpr f32 kDenormalFloor = 1e-25f;

constexpr std::uint32_t kVelvetSeed = 0x5EED1234u;

// Lcg is a deterministic generator: the velvet sequences must be identical on
// every run and every machine, or a listening comparison means nothing.
class Lcg {
 public:
  explicit Lcg(std::uint32_t seed) : state_(seed) {}
  std::uint32_t Next() {
    state_ = state_ * 1664525u + 1013904223u;
    return state_;
  }
  // Below returns a value in [0, bound).
  std::size_t Below(std::size_t bound) {
    return static_cast<std::size_t>(Next() % static_cast<std::uint32_t>(bound));
  }

 private:
  std::uint32_t state_;
};

f32 FlushDenormal(f32 v) { return std::fabs(v) < kDenormalFloor ? 0.0f : v; }

f32 Clamp(f32 v, f32 lo, f32 hi) { return v < lo ? lo : (v > hi ? hi : v); }

}  // namespace

void FieldSynth::BuildVelvet(std::uint32_t seed) {
  // Velvet noise: one +/-1 tap per grid interval, jittered inside it. The grid
  // guarantees the density; the jitter is what stops the sequence being
  // periodic, which would be a comb filter rather than a diffuser.
  Lcg rng(seed);
  for (std::size_t v = 0; v < kVelvetSequences; ++v) {
    VelvetSequence& sequence = velvet_[v];
    sequence.count = kVelvetCount[v];
    const std::size_t grid = kVelvetSpan / sequence.count;
    const f32 norm = 1.0f / std::sqrt(static_cast<f32>(sequence.count));
    for (std::size_t t = 0; t < sequence.count; ++t) {
      sequence.offset[t] = t * grid + rng.Below(grid);
      sequence.sign[t] = (rng.Next() & 1u) != 0u ? norm : -norm;
    }
  }
  // The early sequences: same construction, far denser, and one per channel.
  const std::size_t early_grid = kEarlySpan / kEarlyTaps;
  const f32 early_norm = 1.0f / std::sqrt(static_cast<f32>(kEarlyTaps));
  for (EarlySequence& sequence : early_) {
    for (std::size_t t = 0; t < kEarlyTaps; ++t) {
      sequence.offset[t] = t * early_grid + rng.Below(early_grid);
      sequence.sign[t] = (rng.Next() & 1u) != 0u ? early_norm : -early_norm;
    }
  }
}

// BuildInjection draws one balanced +/-1 vector per layer per channel: four
// positive and four negative entries, so each channel drives the eight lines
// symmetrically. An unbalanced vector is a lateral bias in the field itself —
// with three lines per layer taken alternately the left channel got two of them
// and the right one, and a centred source's space leaned left.
void FieldSynth::BuildInjection(std::uint32_t seed) {
  Lcg rng(seed);
  for (std::size_t layer = 0; layer < kFieldLayers; ++layer) {
    std::array<f32, kFdnLines> signs{1, 1, 1, 1, -1, -1, -1, -1};
    for (std::size_t i = kFdnLines - 1; i > 0; --i) {  // Fisher-Yates
      const std::size_t j = rng.Below(i + 1);
      const f32 tmp = signs[i];
      signs[i] = signs[j];
      signs[j] = tmp;
    }
    const std::size_t first = kLayerFirstLine[layer];
    const std::size_t count = kLayerLineCount[layer];
    const std::size_t left = layer * kStereo;
    f32 power = 0.0f;
    for (std::size_t i = 0; i < kFdnLines; ++i) {
      const bool preferred = i >= first && i < first + count;
      inject_[left][i] = signs[i] * (preferred ? kLayerBias : 1.0f);
      // The right channel's vector is the left's mirrored through the output
      // taps, so whatever the left couples into the left ear, the right couples
      // into the right ear — the field is centred BY CONSTRUCTION rather than by
      // the luck of a random draw, which left it 2.4 dB to the left.
      inject_[left + 1][i] = inject_[left][i] * kTapL[i] * kTapR[i];
      power += inject_[left][i] * inject_[left][i];
    }
    const f32 norm = 1.0f / std::sqrt(power);
    for (std::size_t i = 0; i < kFdnLines; ++i) {
      inject_[left][i] *= norm;
      inject_[left + 1][i] *= norm;
    }
  }
}

void FieldSynth::BuildDamping(f32 t60_seconds) {
  const f32 t60 = t60_seconds > 0.05f ? t60_seconds : 0.05f;
  for (std::size_t i = 0; i < kFdnLines; ++i) {
    const f32 length = static_cast<f32>(kFdnLen[i]);
    // Per-pass gain that yields -60 dB after t60 seconds at low frequency.
    // The allpasses sit inside the loop, so they lengthen it — but NOT by their
    // full length. A Schroeder allpass passes part of its input straight through
    // (gain g) and only the remainder through its delay, so the energy that sets
    // the decay envelope travels a shorter path than delay + allpass. Taking the
    // full length made the measured decay 0.54-0.65 of the configured T60; the
    // effective fraction, calibrated against the Schroeder integration in
    // FieldSynth.DecayMatchesConfig, is about a fifth.
    f32 loop = length;
    for (const std::size_t stage : kAllpassLen[i]) {
      loop += kAllpassLoopShare * static_cast<f32>(stage);
    }
    damp_g_[i] = std::pow(10.0f, -3.0f * loop / (kSampleRate * t60));
    // One-pole lowpass whose Nyquist attenuation makes the treble decay
    // kHfRatio times faster: |H(-1)| = g^(1/kHfRatio - 1).
    const f32 nyquist = std::pow(damp_g_[i], 1.0f / kHfRatio - 1.0f);
    damp_a_[i] = (1.0f - nyquist) / (1.0f + nyquist);
  }
}

void FieldSynth::Configure(f32 t60_seconds, f32 envelopment, RenderTarget target) {
  for (std::size_t i = 0; i < kFdnLines; ++i) {
    mod_rate_[i] = kTwoPi * kModRateHz[i] / kSampleRate;
  }
  const FieldProfile profile =
      target == RenderTarget::kHeadphones ? kHeadphoneProfile : kSpeakerProfile;
  side_gain_ = envelopment * profile.side_scale;
  colour_on_ = profile.rear_scale > 0.0f;
  for (auto& channel : colour_) {
    for (std::size_t bell = 0; bell < kColourBells; ++bell) {
      channel[bell].SetPeaking(kColour[bell].hz, kColour[bell].db * profile.rear_scale,
                               kColour[bell].width);
    }
  }
  balance_split_l_.Configure();
  balance_split_r_.Configure();
  BuildVelvet(kVelvetSeed);
  BuildInjection(kVelvetSeed ^ 0x9E3779B9u);
  BuildDamping(t60_seconds);
  Reset();
}

void FieldSynth::Reset() {
  for (auto& ring : velvet_ring_) ring.fill(0.0f);
  for (auto& line : line_) line.fill(0.0f);
  for (auto& line : allpass_) {
    for (auto& stage : line) stage.fill(0.0f);
  }
  for (auto& ring : early_ring_) ring.fill(0.0f);
  early_pos_ = 0;
  line_pos_.fill(0);
  for (auto& line : allpass_pos_) line.fill(0);
  mod_phase_.fill(0.0f);
  interp_state_.fill(0.0f);
  for (auto& channel : colour_) {
    for (Biquad& bell : channel) bell.Reset();
  }
  balance_split_l_.Reset();
  balance_split_r_.Reset();
  energy_l_.fill(0.0f);
  energy_r_.fill(0.0f);
  trim_l_.fill(1.0f);
  trim_r_.fill(1.0f);
  damp_state_.fill(0.0f);
  velvet_pos_ = 0;
}

// Convolve runs one tap set over a sequence's ring. The ring is written by
// Diffuse; both tap sets read it, which is why a second set costs additions only.
f32 FieldSynth::Convolve(const VelvetSequence& taps, std::size_t sequence) const {
  f32 sum = 0.0f;
  for (std::size_t t = 0; t < taps.count; ++t) {
    const std::size_t read = (velvet_pos_ + kVelvetSpan - taps.offset[t]) % kVelvetSpan;
    sum += taps.sign[t] * velvet_ring_[sequence][read];
  }
  return sum;
}

f32 FieldSynth::Diffuse(std::size_t sequence, f32 x) {
  velvet_ring_[sequence][velvet_pos_] = x;
  return Convolve(velvet_[sequence], sequence);
}

// ReadLine reads one delay line: a plain integer read for a fixed line, and a
// moving fractional read for a modulated one. The fractional part is taken with a
// first-order allpass interpolator — magnitude-unitary, so it neither colours the
// loop nor disturbs the decay the way a linear interpolator's lowpass would.
f32 FieldSynth::ReadLine(std::size_t line) {
  const std::size_t pos = line_pos_[line];
  if (mod_rate_[line] == 0.0f) {
    const std::size_t read = (pos + kFdnCapacity - kFdnLen[line]) % kFdnCapacity;
    return line_[line][read];
  }
  mod_phase_[line] += mod_rate_[line];
  if (mod_phase_[line] > kTwoPi) mod_phase_[line] -= kTwoPi;
  const f32 delay = static_cast<f32>(kFdnLen[line]) +
                    kModDepth * std::sin(mod_phase_[line]);
  const auto whole = static_cast<std::size_t>(delay);
  const f32 frac = delay - static_cast<f32>(whole);
  const f32 near_sample = line_[line][(pos + kFdnCapacity - whole) % kFdnCapacity];
  const f32 far_sample = line_[line][(pos + kFdnCapacity - whole - 1) % kFdnCapacity];
  const f32 coefficient = (1.0f - frac) / (1.0f + frac);
  interp_state_[line] =
      FlushDenormal(coefficient * (far_sample - interp_state_[line]) + near_sample);
  return interp_state_[line];
}

// Allpass runs line i's in-loop diffuser: unity magnitude, dispersive phase.
f32 FieldSynth::Allpass(std::size_t line, f32 x) {
  f32 v = x;
  for (std::size_t stage = 0; stage < kLineStages; ++stage) {
    auto& ring = allpass_[line][stage];
    std::size_t& pos = allpass_pos_[line][stage];
    const std::size_t read =
        (pos + kAllpassCapacity - kAllpassLen[line][stage]) % kAllpassCapacity;
    const f32 delayed = ring[read];
    const f32 next = v - kAllpassGain * delayed;
    ring[pos] = FlushDenormal(next);
    pos = (pos + 1) % kAllpassCapacity;
    v = delayed + kAllpassGain * next;
  }
  return v;
}

// EarlyDiffuse convolves one channel's summed send with its dense tap set: 300
// signed taps over 40 ms, which is 7500 events per second of pure, structureless
// density — and still additions only.
f32 FieldSynth::EarlyDiffuse(std::size_t channel, f32 x) {
  early_ring_[channel][early_pos_] = x;
  const EarlySequence& taps = early_[channel];
  f32 sum = 0.0f;
  for (std::size_t t = 0; t < kEarlyTaps; ++t) {
    const std::size_t read = (early_pos_ + kEarlySpan - taps.offset[t]) % kEarlySpan;
    sum += taps.sign[t] * early_ring_[channel][read];
  }
  return sum;
}

// Colour applies the rear-ness bells to one channel of the field.
f32 FieldSynth::Colour(std::size_t channel, f32 x) {
  if (!colour_on_) return x;
  f32 v = x;
  for (Biquad& bell : colour_[channel]) v = bell.Process(v);
  return v;
}

// Balance holds the field's long-term left/right image, per band (M5).
void FieldSynth::Balance(f32& left, f32& right) {
  std::array<f32, kSplitBands> bands_l{};
  std::array<f32, kSplitBands> bands_r{};
  balance_split_l_.Split(left, bands_l);
  balance_split_r_.Split(right, bands_r);
  f32 sum_l = 0.0f;
  f32 sum_r = 0.0f;
  for (std::size_t b = 0; b < kSplitBands; ++b) {
    energy_l_[b] += kBalanceEma * (bands_l[b] * bands_l[b] - energy_l_[b]);
    energy_r_[b] += kBalanceEma * (bands_r[b] * bands_r[b] - energy_r_[b]);
    const f32 mean = 0.5f * (energy_l_[b] + energy_r_[b]);
    if (mean > 1e-14f) {
      const f32 want_l = Clamp(std::sqrt(mean / (energy_l_[b] + 1e-14f)),
                               1.0f / kMaxBalanceTrim, kMaxBalanceTrim);
      const f32 want_r = Clamp(std::sqrt(mean / (energy_r_[b] + 1e-14f)),
                               1.0f / kMaxBalanceTrim, kMaxBalanceTrim);
      trim_l_[b] += kBalanceSlew * (want_l - trim_l_[b]);
      trim_r_[b] += kBalanceSlew * (want_r - trim_r_[b]);
    }
    sum_l += trim_l_[b] * bands_l[b];
    sum_r += trim_r_[b] * bands_r[b];
  }
  left = sum_l;
  right = sum_r;
}

// InjectAndAdvance runs one FDN sample: read every line, damp it, mix through
// the Householder matrix, add the new input and write back.
void FieldSynth::InjectAndAdvance(const std::array<f32, kFdnLines>& input,
                                  std::array<f32, kFdnLines>& tapped) {
  f32 sum = 0.0f;
  for (std::size_t i = 0; i < kFdnLines; ++i) {
    const f32 out = Allpass(i, ReadLine(i));
    damp_state_[i] = FlushDenormal(damp_a_[i] * damp_state_[i] +
                                   (1.0f - damp_a_[i]) * out);
    tapped[i] = damp_g_[i] * damp_state_[i];
    sum += tapped[i];
  }
  const f32 shared = kHouseholder * sum;
  for (std::size_t i = 0; i < kFdnLines; ++i) {
    line_[i][line_pos_[i]] = tapped[i] - shared + input[i];
    line_pos_[i] = (line_pos_[i] + 1) % kFdnCapacity;
  }
}

StereoSample FieldSynth::Process(const FieldSends& sends, const FieldSend& early) {
  std::array<f32, kFdnLines> input{};
  const f32 early_left = early.left;
  const f32 early_right = early.right;
  for (std::size_t layer = 0; layer < kFieldLayers; ++layer) {
    const std::size_t sequence = layer * kStereo;
    const f32 left = Diffuse(sequence, sends[layer].left);
    const f32 right = Diffuse(sequence + 1, sends[layer].right);

    for (std::size_t i = 0; i < kFdnLines; ++i) {
      input[i] += inject_[sequence][i] * left + inject_[sequence + 1][i] * right;
    }
  }
  velvet_pos_ = (velvet_pos_ + 1) % kVelvetSpan;
  early_pos_ = (early_pos_ + 1) % kEarlySpan;
  std::array<f32, kFdnLines> tapped{};
  InjectAndAdvance(input, tapped);
  f32 left = 0.0f;
  f32 right = 0.0f;
  for (std::size_t i = 0; i < kFdnLines; ++i) {
    left += kTapL[i] * tapped[i];
    right += kTapR[i] * tapped[i];
  }
  left = left * kTapNorm + kEarlyMix * EarlyDiffuse(0, early_left);
  right = right * kTapNorm + kEarlyMix * EarlyDiffuse(1, early_right);
  // Colour the field (M4), then restore its long-term balance per band (M5): the
  // two ears are different random draws and do not come out equal on their own.
  left = Colour(0, left);
  right = Colour(1, right);
  Balance(left, right);
  // Mid/side placement: the mid share is fixed so the field survives a mono
  // sum; the side share is the user's envelopment knob.
  const f32 mid = 0.5f * (left + right) * kFieldMid;
  const f32 side = 0.5f * (left - right) * side_gain_;
  return StereoSample{mid + side, mid - side};
}

}  // namespace audiologic
