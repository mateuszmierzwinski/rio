#include "third_party/c/audiologic/core/dsp/output_stage.h"

namespace audiologic {

void OutputStage::Configure(const OutputParams& params) {
  hpf_left_.SetButterworthHighpass(params.highpass_hz);
  hpf_right_.SetButterworthHighpass(params.highpass_hz);
  shelf_on_ = params.treble_db != 0.0f;
  if (shelf_on_) {
    shelf_left_.SetHighShelf(params.treble_hz, params.treble_db);
    shelf_right_.SetHighShelf(params.treble_hz, params.treble_db);
  }
  bass_on_ = params.bass_db != 0.0f;
  if (bass_on_) {
    bass_left_.SetLowShelf(kBassShelfHz, params.bass_db);
    bass_right_.SetLowShelf(kBassShelfHz, params.bass_db);
  }
  limiter_.SetCeiling(params.ceiling_db);
  haas_delay_ = params.haas_delay;
  haas_on_left_ = params.haas_on_left;
}

void OutputStage::Reset() {
  hpf_left_.Reset();
  hpf_right_.Reset();
  shelf_left_.Reset();
  shelf_right_.Reset();
  bass_left_.Reset();
  bass_right_.Reset();
  haas_buf_.fill(0.0f);
  haas_pos_ = 0;
}

StereoSample OutputStage::ApplyHaas(StereoSample in) {
  if (haas_delay_ == 0) return in;  // disabled: no delay, no buffering
  const f32 src = haas_on_left_ ? in.left : in.right;
  haas_buf_[haas_pos_] = src;
  const f32 delayed = haas_buf_[(haas_pos_ + kMaxHaasDelay - haas_delay_) & kHaasMask];
  haas_pos_ = (haas_pos_ + 1) & kHaasMask;
  return haas_on_left_ ? StereoSample{delayed, in.right}
                       : StereoSample{in.left, delayed};
}

StereoSample OutputStage::ApplyTone(f32 l, f32 r) {
  if (bass_on_) {
    l = bass_left_.Process(l);
    r = bass_right_.Process(r);
  }
  if (shelf_on_) {
    l = shelf_left_.Process(l);
    r = shelf_right_.Process(r);
  }
  return StereoSample{l, r};
}

StereoSample OutputStage::Process(StereoSample in) {
  const StereoSample h = ApplyHaas(in);
  const StereoSample tone = ApplyTone(hpf_left_.Process(h.left),
                                      hpf_right_.Process(h.right));
  return StereoSample{limiter_.Process(tone.left), limiter_.Process(tone.right)};
}

}  // namespace audiologic
