#include "third_party/c/audiologic/core/dsp/matrix_render.h"

#include <cmath>

#include "third_party/c/audiologic/core/dsp/portable_math.h"

namespace audiologic {
namespace {

// The band the colour is normalised over: normalising over the whole spectrum
// would let energy outside the audible surround range set the makeup gain.
constexpr f32 kNormaliseLowHz = 100.0f;
constexpr f32 kNormaliseHighHz = 16000.0f;
constexpr int kNormalisePoints = 96;

f32 DbToLinear(f32 db) { return std::pow(10.0f, db / 20.0f); }

// The correlator time constant. It has to sit between two rates: slower than the
// steering it compensates (8 ms attack) or it chases its own tail, faster than
// the material changes it must follow. Measured block-level swing on the
// alternating-pan probe: 1.21 dB at 200 ms, 1.04 at 120, and inside the 1 dB
// bound from 60 ms down. 60 keeps the widest margin against the steering.
constexpr f32 kBalanceTrackMs = 60.0f;
// Nothing to balance below this: silence has no correlation, and dividing by it
// produces an extraction that swings on noise.
constexpr f32 kBalanceFloor = 1e-9f;

// Dimension tilts the front/back balance: negative pulls the image forward,
// positive pushes it back. +/-3 dB end to end, which is as far as a tilt can go
// before it stops being a tilt and starts being a level control.
f32 DimensionGain(f32 dimension) {
  return std::pow(2.0f, 0.5f * dimension);
}

}  // namespace

void MatrixRender::Configure(const ProcessorConfig& cfg, bool stereo_rear) {
  stereo_rear_ = stereo_rear;
  const f32 scale = cfg.render_target == RenderTarget::kHeadphones
                        ? kRearScaleHeadphones
                        : kRearScaleSpeakers;
  BuildColour(scale);
  colour_makeup_ = NormaliseColour();
  rear_gain_ = DbToLinear(kRearBaseDb) * cfg.surround_gain *
               DimensionGain(cfg.dimension);
  track_ = 1.0f - std::exp(-1.0f / (kBalanceTrackMs * kSamplesPerMs));
  crossfeed_ = stereo_rear ? DbToLinear(kRearCrossfeedDb) : 0.0f;
  // The opposite-ear copy redistributes the surround rather than adding to it:
  // without this the cross-feed is a free decibel, and a decoder that is quietly
  // louder than the bypass wins every A/B for the wrong reason.
  rear_gain_ /= std::sqrt(1.0f + crossfeed_ * crossfeed_);
  delay_samples_ = ClampDelaySamples(stereo_rear ? kSteerSurroundDelayMs
                                                 : kSurroundDelayMs);
  crossfeed_samples_ = ClampDelaySamples(kRearItdMs);
  Reset();
}

void MatrixRender::Reset() {
  for (auto& channel : colour_) {
    for (Biquad& bell : channel) bell.Reset();
  }
  for (DelayLine& line : surround_delay_) line.Reset();
  for (DelayLine& line : crossfeed_delay_) line.Reset();
  cross_energy_ = 0.0f;
  counterpart_energy_ = 0.0f;
}

// TrackBalance keeps the two statistics the extraction solution needs: how much
// of the counterpart is actually present in the front, and how big the
// counterpart is.
void MatrixRender::TrackBalance(f32 front_left, f32 front_right,
                                f32 counterpart_left, f32 counterpart_right) {
  const f32 cross = front_left * counterpart_left + front_right * counterpart_right;
  const f32 energy = counterpart_left * counterpart_left +
                     counterpart_right * counterpart_right;
  cross_energy_ += track_ * (cross - cross_energy_);
  counterpart_energy_ += track_ * (energy - counterpart_energy_);
}

// Extraction solves e^2 - 2*rho*e + g^2 = 0 for the smaller root, which is the
// fraction that makes what leaves the fronts and what is placed cancel in
// energy. See the header for why rho cannot be assumed.
f32 MatrixRender::Extraction() const {
  if (counterpart_energy_ < kBalanceFloor) return rear_gain_;
  const f32 rho = cross_energy_ / counterpart_energy_;
  const f32 discriminant = rho * rho - rear_gain_ * rear_gain_;
  const f32 solution = discriminant > 0.0f
                           ? rho - std::sqrt(discriminant)
                           : rho;
  return solution < 0.0f ? 0.0f : (solution > 1.5f ? 1.5f : solution);
}

void MatrixRender::BuildColour(f32 scale) {
  for (std::size_t channel = 0; channel < kStereo; ++channel) {
    for (std::size_t bell = 0; bell < kColourBells; ++bell) {
      colour_[channel][bell].SetPeaking(kColourHz[bell], kColourDb[bell] * scale,
                                        kColourWidthOct[bell]);
    }
  }
}

// NormaliseColour returns the gain that makes the cascade unit-energy across the
// surround band. It shapes the field; it may not make it quieter.
f32 MatrixRender::NormaliseColour() const {
  const f64 ratio = std::log(static_cast<f64>(kNormaliseHighHz / kNormaliseLowHz));
  f64 sum = 0.0;
  for (int i = 0; i < kNormalisePoints; ++i) {
    const f64 t = static_cast<f64>(i) / (kNormalisePoints - 1);
    const f32 hz = kNormaliseLowHz * static_cast<f32>(std::exp(ratio * t));
    f64 magnitude = 1.0;
    for (const Biquad& bell : colour_[0]) magnitude *= bell.MagnitudeAt(hz);
    sum += magnitude * magnitude;
  }
  const f64 rms = std::sqrt(sum / kNormalisePoints);
  return rms > 0.0 ? static_cast<f32>(1.0 / rms) : 1.0f;
}

f32 MatrixRender::ColourMagnitudeDb(f32 hz) const {
  f64 magnitude = colour_makeup_;
  for (const Biquad& bell : colour_[0]) magnitude *= bell.MagnitudeAt(hz);
  return Db(magnitude);
}

f32 MatrixRender::Colour(std::size_t channel, f32 x) {
  f32 v = x * colour_makeup_;
  for (Biquad& bell : colour_[channel]) v = bell.Process(v);
  return v;
}

// PlaceSurround delays, colours and cross-feeds the two surround signals. The
// cross-feed is the inter-aural time difference that reads as "around" rather
// than "beside"; it is off for the passive decoder, whose surround is one mono
// signal already present in both ears antisymmetrically.
StereoSample MatrixRender::PlaceSurround(f32 left, f32 right) {
  surround_delay_[0].Write(left);
  surround_delay_[1].Write(right);
  const f32 placed_left = Colour(0, surround_delay_[0].Read(delay_samples_));
  const f32 placed_right = Colour(1, surround_delay_[1].Read(delay_samples_));
  crossfeed_delay_[0].Write(placed_left);
  crossfeed_delay_[1].Write(placed_right);
  if (crossfeed_ <= 0.0f) return StereoSample{placed_left, placed_right};
  return StereoSample{
      placed_left + crossfeed_ * crossfeed_delay_[1].Read(crossfeed_samples_),
      placed_right + crossfeed_ * crossfeed_delay_[0].Read(crossfeed_samples_)};
}

StereoSample MatrixRender::Render(const MatrixBus& bus) {
  const StereoSample placed = PlaceSurround(bus.surround_left, bus.surround_right);
  // The fronts give up what is about to be placed. For the passive decoder the
  // surround is the difference signal, so this is antisymmetric and the mono sum
  // is untouched by construction.
  // The centre the decoder took out of the fronts goes straight back: on two
  // speakers a discrete centre and a phantom centre are the same sound.
  // The front is reconstructed before anything is taken out of it: what the
  // steering removed is added back, and the balancing share of the surround is
  // then extracted, so how hard the servo happens to be working does not change
  // how loud the music is.
  const f32 raw_left = bus.left + bus.front_removed_left + bus.centre;
  const f32 raw_right = bus.right + bus.front_removed_right + bus.centre;
  TrackBalance(raw_left, raw_right, bus.front_counterpart_left,
               bus.front_counterpart_right);
  const f32 extraction = Extraction();
  const f32 front_left = raw_left - extraction * bus.front_counterpart_left;
  const f32 front_right = raw_right - extraction * bus.front_counterpart_right;
  const f32 rear_right = stereo_rear_ ? placed.right : -placed.left;
  return StereoSample{front_left + rear_gain_ * placed.left,
                      front_right + rear_gain_ * rear_right};
}

}  // namespace audiologic
