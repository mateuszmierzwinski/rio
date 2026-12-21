#include "third_party/c/audiologic/core/dsp/ambient_render.h"

#include <cmath>

#include "third_party/c/audiologic/core/dsp/portable_math.h"

namespace audiologic {
namespace {

constexpr f32 kPi = 3.14159265358979323846f;
constexpr f32 kBinHz = static_cast<f32>(kSampleRate) / kWolaSize;  // 46.875 Hz
constexpr std::size_t kHighBin = 341;  // ~16 kHz: air is left alone

// Cplx is one spectral bin. Local to the renderer's arithmetic.
struct Cplx {
  f32 re;
  f32 im;
};

// TargetProfile is how hard the field may be pushed for a given playback.
// Speakers: acoustic crosstalk already widens out-of-phase content, so a gentler
// phase spread and rotation keep the image stable and the sweet spot usable, and
// the bass guard sits higher for mono-safe lows. Headphones: no crosstalk, so
// the full lateral cues are available.
// The two angles are RMS values across frequency at full spread on a fully
// diffuse bin: the pattern below has unit RMS, so its peaks reach about twice
// these (clamped to a quarter turn). Speakers stay gentle — acoustic crosstalk
// already widens out-of-phase content, a strong anti-phase field destabilises the
// image and the sweet spot, and mono-summed bass has to survive: an RMS
// inter-channel time difference of 2*phi = 60 degrees and a 51 degree RMS
// mid<->side exchange. Headphones have no crosstalk at all, so they get 120 and
// 80 degrees — the speakers numbers were being applied to headphones by default,
// which is most of why the effect was reported as barely audible there.
struct TargetProfile {
  f32 phi_rms;
  f32 rho_rms;
  f32 rear_scale;
  std::size_t low_bin;
};

constexpr TargetProfile kSpeakers{kPi / 5.0f, 1.30f, 0.6f, 6};    // ~281 Hz
constexpr TargetProfile kHeadphones{kPi / 4.2f, 1.55f, 1.0f, 4};  // ~187 Hz
constexpr f32 kMaxAngle = kPi / 2.0f;

// kPatternNorm turns the two-sinusoid patterns below into unit-RMS functions.
// Without it the RMS angle is only half the nominal one and the reconstruction
// is inaudibly weak — measured at +2% side/mid on ambience-like content, where
// the same profile normalised gives +30%.
constexpr f32 kPatternNorm = 1.0f / 0.50990195f;  // 1/sqrt(0.6^2/2 + 0.4^2/2)

f32 Clamp(f32 v, f32 lo, f32 hi) { return v < lo ? lo : (v > hi ? hi : v); }

TargetProfile ProfileFor(RenderTarget target) {
  return target == RenderTarget::kHeadphones ? kHeadphones : kSpeakers;
}

// RotationPattern and PhasePattern are sign-alternating, mutually incommensurate
// functions of bin index in [-1, 1].
//
// THEIR PERIODS MUST BE SHORTER THAN A SOURCE'S BANDWIDTH. Each of these angles
// displaces a single bin laterally — the rotation as a level difference, the phase
// as a time difference — and it is only their ALTERNATION across frequency that
// turns that into width instead of panning. A source whose whole spectrum sits
// inside one half-cycle gets pushed bodily to one side: at 122- and 212-bin
// periods a centred voice came out 7.2 dB louder in the left ear, a singer
// standing at the listener's left eye. Broadband noise averages over the pattern
// and shows none of it, which is why every probe here missed it.
//
// 13 and 19 bins is 610 and 890 Hz, so anything with the bandwidth of a voice
// crosses several cycles and is pushed both ways equally. The rotation can afford
// that rate because it is a real matrix and contributes no group delay at all; the
// phase pattern, which does, alternates more slowly (37 and 53 bins = 1.7 and
// 2.5 kHz) with a correspondingly smaller angle to stay inside the bound. Slow = the group delay they
// can introduce stays sub-millisecond (see the header's bound); incommensurate =
// the level dispersion and the phase dispersion do not line up, so the field
// reads as populated rather than as one periodic sweep.
f32 RotationPattern(std::size_t k) {
  const f32 x = static_cast<f32>(k);
  return kPatternNorm * (0.6f * std::sin(2.0f * kPi * x / 13.0f) +
                         0.4f * std::sin(2.0f * kPi * x / 19.0f + 1.7f));
}

f32 PhasePattern(std::size_t k) {
  const f32 x = static_cast<f32>(k);
  return kPatternNorm * (0.6f * std::sin(2.0f * kPi * x / 37.0f + 0.9f) +
                         0.4f * std::sin(2.0f * kPi * x / 53.0f + 2.4f));
}

// LogBell returns a Gaussian bell in dB, `width` octaves wide, centred on
// centre_hz — the building block of the rear-ness curve.
f32 LogBell(f32 hz, f32 centre_hz, f32 width_oct, f32 gain_db) {
  const f32 octaves = std::log2(hz / centre_hz) / width_oct;
  return gain_db * std::exp(-0.5f * octaves * octaves);
}

// RearnessDb is the mild HRTF-derived front-to-back difference: the pinna shadow
// that dips presence through 3-6 kHz, the notch near 9 kHz, and the slight
// low-mid lift of a source behind the head. Deliberately small — it colours only
// the diffuse share, and a strong curve would make the field sound filtered
// rather than placed.
f32 RearnessDb(f32 hz) {
  return LogBell(hz, 4500.0f, 0.9f, -2.5f) + LogBell(hz, 9000.0f, 0.5f, -1.5f) +
         LogBell(hz, 700.0f, 1.0f, 1.0f);
}

// RotateMidSide exchanges mid and side energy by angle rho. In the mid/side
// basis this is a plain rotation; conjugating it with the (self-inverse) M/S
// matrix collapses to this asymmetric L/R rotation, which is why it costs four
// multiplies. Unitary: bin energy is unchanged.
void RotateMidSide(Cplx& l, Cplx& r, f32 c, f32 s) {
  const Cplx nl{c * l.re + s * r.re, c * l.im + s * r.im};
  const Cplx nr{c * r.re - s * l.re, c * r.im - s * l.im};
  l = nl;
  r = nr;
}

// ApplyConjugatePhase rotates L by +phi and R by -phi: an inter-channel time
// difference of 2*phi at this frequency, with both magnitudes untouched.
void ApplyConjugatePhase(Cplx& l, Cplx& r, f32 c, f32 s) {
  const Cplx nl{l.re * c - l.im * s, l.re * s + l.im * c};
  const Cplx nr{r.re * c + r.im * s, -r.re * s + r.im * c};
  l = nl;
  r = nr;
}

}  // namespace

void AmbientRenderer::Configure(f32 spread, f32 depth, f32 direct_spread,
                                RenderTarget target) {
  const TargetProfile p = ProfileFor(target);
  depth_ = depth;
  low_bin_ = p.low_bin;
  high_bin_ = kHighBin;
  f64 energy = 0.0;
  std::size_t counted = 0;
  for (std::size_t k = 0; k < kWolaBins; ++k) {
    rho_[k] = Clamp(p.rho_rms * spread * RotationPattern(k), -kMaxAngle, kMaxAngle);
    phi_[k] = Clamp(p.phi_rms * spread * PhasePattern(k), -kMaxAngle, kMaxAngle);
    direct_phi_[k] =
        Clamp(p.phi_rms * direct_spread * PhasePattern(k), -kMaxAngle, kMaxAngle);
    rear_[k] = std::pow(10.0f, RearnessDb(k * kBinHz + kBinHz) / 20.0f);
    if (k >= low_bin_ && k < high_bin_) {
      energy += static_cast<f64>(rear_[k]) * rear_[k];
      ++counted;
    }
  }
  // Normalise the colour to unit energy over the rendered band, then fade it in
  // with the spread: the field is shaped, never made quieter.
  const f32 norm = counted > 0 ? static_cast<f32>(1.0 / std::sqrt(energy / counted)) : 1.0f;
  for (std::size_t k = 0; k < kWolaBins; ++k) {
    rear_[k] = 1.0f + spread * p.rear_scale * (rear_[k] * norm - 1.0f);
  }
  Reset();
}

void AmbientRenderer::Reset() {
  trim_l_.fill(1.0f);
  trim_r_.fill(1.0f);
  trim_phase_.fill(0.0f);
}

// BandOf maps a bin to one of kBalanceBands logarithmic bands, so the balance is
// held where the ear judges it rather than uniformly across the spectrum.
std::size_t AmbientRenderer::BandOf(std::size_t bin) const {
  const auto band = static_cast<std::size_t>(BandPosition(bin));
  return band < kBalanceBands ? band : kBalanceBands - 1;
}

// BandPosition is the bin's continuous coordinate in band space, so the trims can
// be interpolated rather than stepped: a step at a band edge is a discontinuity in
// magnitude and phase across frequency, which is time smear — the same trap the
// dispersion patterns are shaped to avoid. Stepping the trims measured 56 samples
// of group delay against a 48-sample bound.
f32 AmbientRenderer::BandPosition(std::size_t bin) const {
  const f32 span = std::log2(static_cast<f32>(high_bin_) / static_cast<f32>(low_bin_));
  const f32 pos = std::log2(static_cast<f32>(bin) / static_cast<f32>(low_bin_)) / span;
  return pos * kBalanceBands;
}

// InterpolateTrim reads a per-band trim at a continuous position, linearly between
// band centres and flat outside the ends.
f32 AmbientRenderer::InterpolateTrim(const std::array<f32, kBalanceBands>& trim,
                                     f32 position) const {
  const f32 centred = position - 0.5f;
  const f32 clamped = Clamp(centred, 0.0f, static_cast<f32>(kBalanceBands - 1));
  const auto low = static_cast<std::size_t>(clamped);
  const std::size_t high = low + 1 < kBalanceBands ? low + 1 : low;
  const f32 frac = clamped - static_cast<f32>(low);
  return trim[low] + frac * (trim[high] - trim[low]);
}

void AmbientRenderer::Render(StereoSpectrum& spectrum, const AmbientSplit& split) {
  const StereoSpectrum before = spectrum;
  for (std::size_t i = low_bin_; i < high_bin_; ++i) {
    RenderOneBin(spectrum, i, split);
  }
  UpdateBalance(before, spectrum);
  ApplyBalance(spectrum);
}

// UpdateBalance measures how far each band's left/right split moved and works out
// the trim that puts it back, at constant band energy. Smoothed across frames and
// clamped, so it corrects an image shift without pumping or fighting the effect.
void AmbientRenderer::UpdateBalance(const StereoSpectrum& before,
                                    const StereoSpectrum& after) {
  constexpr f32 kEps = 1e-20f;
  constexpr f32 kSlew = 0.25f;
  constexpr f32 kMaxTrim = 2.0f;
  std::array<f32, kBalanceBands> in_l{}, in_r{}, out_l{}, out_r{};
  std::array<f32, kBalanceBands> in_cr{}, in_ci{}, out_cr{}, out_ci{};
  for (std::size_t i = low_bin_; i < high_bin_; ++i) {
    const std::size_t b = BandOf(i);
    in_l[b] += before.lre[i] * before.lre[i] + before.lim[i] * before.lim[i];
    in_r[b] += before.rre[i] * before.rre[i] + before.rim[i] * before.rim[i];
    out_l[b] += after.lre[i] * after.lre[i] + after.lim[i] * after.lim[i];
    out_r[b] += after.rre[i] * after.rre[i] + after.rim[i] * after.rim[i];
    // Cross-spectra: their argument is the band's mean inter-channel phase.
    in_cr[b] += before.lre[i] * before.rre[i] + before.lim[i] * before.rim[i];
    in_ci[b] += before.lim[i] * before.rre[i] - before.lre[i] * before.rim[i];
    out_cr[b] += after.lre[i] * after.rre[i] + after.lim[i] * after.rim[i];
    out_ci[b] += after.lim[i] * after.rre[i] - after.lre[i] * after.rim[i];
  }
  for (std::size_t b = 0; b < kBalanceBands; ++b) {
    const f32 total_in = in_l[b] + in_r[b];
    const f32 total_out = out_l[b] + out_r[b];
    if (total_in < kEps || total_out < kEps) continue;
    const f32 want_l = (in_l[b] / total_in) * total_out;
    const f32 want_r = (in_r[b] / total_in) * total_out;
    const f32 gl = Clamp(std::sqrt(want_l / (out_l[b] + kEps)), 1.0f / kMaxTrim, kMaxTrim);
    const f32 gr = Clamp(std::sqrt(want_r / (out_r[b] + kEps)), 1.0f / kMaxTrim, kMaxTrim);
    trim_l_[b] += kSlew * (gl - trim_l_[b]);
    trim_r_[b] += kSlew * (gr - trim_r_[b]);
    // Restore the band's mean inter-channel phase to the one it arrived with, so
    // the dispersion cannot leave a net time difference — a source's own panning
    // is preserved, only the shift the renderer introduced is undone.
    const f32 drift = Atan2(out_ci[b], out_cr[b]) - Atan2(in_ci[b], in_cr[b]);
    const f32 wrapped = Atan2(std::sin(drift), std::cos(drift));
    trim_phase_[b] += kSlew * (-0.5f * wrapped - trim_phase_[b]);
  }
}

void AmbientRenderer::ApplyBalance(StereoSpectrum& s) const {
  for (std::size_t i = low_bin_; i < high_bin_; ++i) {
    const f32 pos = BandPosition(i);
    const f32 gl = InterpolateTrim(trim_l_, pos);
    const f32 gr = InterpolateTrim(trim_r_, pos);
    const f32 phase = InterpolateTrim(trim_phase_, pos);
    const f32 c = std::cos(phase), sn = std::sin(phase);
    Cplx l{s.lre[i] * gl, s.lim[i] * gl};
    Cplx r{s.rre[i] * gr, s.rim[i] * gr};
    ApplyConjugatePhase(l, r, c, sn);  // conjugate: +trim on L, -trim on R
    const std::size_t m = kWolaSize - i;
    s.lre[i] = l.re; s.lim[i] = l.im;
    s.rre[i] = r.re; s.rim[i] = r.im;
    s.lre[m] = l.re; s.lim[m] = -l.im;
    s.rre[m] = r.re; s.rim[m] = -r.im;
  }
}

// Gate scales an angle down where rotating by it would take energy OUT of the
// sides (see AmbientSplit::CrossReal). The steering is done by MAGNITUDE, never by
// flipping the sign: a sign flip between neighbouring bins is a discontinuity in
// the phase across frequency, which is exactly the fast-varying phase this design
// forbids — measured at 3 ms of group delay and 8% of an impulse arriving late
// when the first fix for the narrowing did flip signs. Both inputs vary smoothly
// with frequency, so the gate does too.
f32 Gate(f32 angle, f32 normalised_cross) {
  return 0.5f + 0.5f * std::tanh(1.5f * angle * normalised_cross);
}

// Room converts a bin's remaining widening headroom into an angle scale. It
// reaches full strength once a bin is comfortably centre-dominant (M > 3S) and
// tapers to nothing at mid/side balance, so already-wide content is untouched
// without the whole effect being halved on ordinary material.
f32 Room(f32 headroom) { return headroom >= 0.5f ? 1.0f : 2.0f * headroom; }

// BinGain is the bin's deliberate level change: the rear-ness colour, and the
// depth balance.
//
// DEPTH IS A DIRECT/DIFFUSE BALANCE, d^(w - 0.5): it lifts the diffuse bins and
// TRIMS the direct ones, because the ratio between direct sound and the space
// around it is the ear's primary distance cue. Merely boosting the ambience (what
// this did before) makes a mix wetter without moving anything away; trading one
// against the other is what pushes a source back into the room. d = 1 is exactly
// neutral, and a coherent source at w = 0 with d = 1 keeps unity gain exactly.
f32 AmbientRenderer::BinGain(std::size_t i, f32 weight) const {
  const f32 colour = 1.0f + weight * (rear_[i] - 1.0f);
  return colour * std::pow(depth_, weight - 0.5f);
}

void AmbientRenderer::RenderOneBin(StereoSpectrum& s, std::size_t i,
                                   const AmbientSplit& split) const {
  const f32 weight = split.Weight()[i];
  // Angles scale with the AMPLITUDE-domain weight sqrt(w) — the ambient weight
  // is a power fraction, and these angles act on amplitudes — while the gains
  // below scale with w itself. w = 0 still gives the identity transform, so a
  // coherent source is untouched either way; a half-diffuse bin gets 0.71 of the
  // angle instead of 0.50, which is the difference between an effect that is
  // audible on ordinary material and one that is not.
  // Scaled by the room the bin has to widen, so a bin that is already at mid/side
  // balance is left exactly alone, and directed so the transfer is always outward.
  const f32 amplitude = std::sqrt(weight) * Room(split.Headroom()[i]);
  const f32 rho = rho_[i] * amplitude * Gate(rho_[i], split.CrossReal()[i]);
  const f32 phi = phi_[i] * amplitude * Gate(phi_[i], -split.CrossImag()[i]) +
                  direct_phi_[i] * (1.0f - amplitude);
  const f32 gain = BinGain(i, weight);
  Cplx l = Cplx{s.lre[i] * gain, s.lim[i] * gain};
  Cplx r = Cplx{s.rre[i] * gain, s.rim[i] * gain};
  RotateMidSide(l, r, std::cos(rho), std::sin(rho));
  ApplyConjugatePhase(l, r, std::cos(phi), std::sin(phi));
  const std::size_t m = kWolaSize - i;  // conjugate mirror keeps the signal real
  s.lre[i] = l.re; s.lim[i] = l.im;
  s.rre[i] = r.re; s.rim[i] = r.im;
  s.lre[m] = l.re; s.lim[m] = -l.im;
  s.rre[m] = r.re; s.rim[m] = -r.im;
}

}  // namespace audiologic
