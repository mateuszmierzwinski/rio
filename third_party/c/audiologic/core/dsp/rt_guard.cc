#include "third_party/c/audiologic/core/dsp/rt_guard.h"

namespace audiologic {

bool RtGuard::BeginBlock(std::int64_t now_ns) {
  if (now_ns - last_end_ns_ > kSleepGapNs) burst_ns_ = 0;
  block_start_ns_ = now_ns;
  const bool process = burst_ns_ < kBurstBudgetNs;
  if (!process) relief_blocks_.fetch_add(1, std::memory_order_relaxed);
  NoteMode(process);
  return process;
}

void RtGuard::EndBlock(std::int64_t now_ns) {
  const std::int64_t spent = now_ns - block_start_ns_;
  burst_ns_ += spent > 0 ? spent : 0;
  last_end_ns_ = now_ns;
}

// A burst is one event however many blocks it costs, so the log reads as "this
// happened twice today" rather than as a number that depends on the quantum.
void RtGuard::NoteMode(bool processing) {
  if (processing == processing_) return;
  processing_ = processing;
  fade_remaining_ = kGuardFadeFrames;
  if (!processing) {
    relief_events_.fetch_add(1, std::memory_order_relaxed);
  }
}

void RtGuard::SmoothTransition(f32* left, f32* right, std::uint32_t frames) {
  const std::uint32_t fade = fade_remaining_ < frames ? fade_remaining_ : frames;
  for (std::uint32_t i = 0; i < fade; ++i) {
    const f32 t = static_cast<f32>(kGuardFadeFrames - fade_remaining_ + i) /
                  static_cast<f32>(kGuardFadeFrames);
    left[i] = hold_left_ + t * (left[i] - hold_left_);
    right[i] = hold_right_ + t * (right[i] - hold_right_);
  }
  fade_remaining_ -= fade;
  if (frames > 0) {
    hold_left_ = left[frames - 1];
    hold_right_ = right[frames - 1];
  }
}

void RtGuard::Reset() {
  block_start_ns_ = 0;
  last_end_ns_ = 0;
  burst_ns_ = 0;
  processing_ = true;
  fade_remaining_ = 0;
  hold_left_ = 0.0f;
  hold_right_ = 0.0f;
}

}  // namespace audiologic
