// Bounds the work the audio callback does between two sleeps.
//
// PipeWire lowers RLIMIT_RTTIME to 200 ms inside the client process (module-rt,
// `rt.time.soft`/`rt.time.hard`) and runs the callback on a SCHED_RR thread, so
// roughly 200 ms of computing without a blocking wait is an instant SIGKILL —
// and because soft equals hard there is not even a SIGXCPU first. The unit's
// `LimitRTTIME=infinity` cannot prevent it: the limit is lowered from inside our
// own process, after systemd has set it, and lowering a hard limit is one-way.
//
// The graph reaches that state by catching up: after a suspend/resume (every
// Spotify track boundary suspends the nodes) the driver can run many cycles
// back to back, and at ~7 ms of DSP per cycle it takes only a few dozen of them.
// Losing the daemon costs the listener the rest of the song and every setting
// until it restarts, so the DSP is what must give way — never the process.
//
// The guard is pure and clock-agnostic: the caller passes the time, so the whole
// behaviour is unit-testable without a real-time thread.
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_RT_GUARD_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_RT_GUARD_H_

#include <atomic>
#include <cstdint>

#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

// A gap this long between one block ending and the next beginning means the
// thread genuinely waited, which is what resets the kernel's real-time counter.
// A catch-up burst has essentially no gap; an ordinary 2048-frame cycle has
// ~35 ms of it.
inline constexpr std::int64_t kSleepGapNs = 500'000;  // 0.5 ms

// How much uninterrupted DSP time is allowed before the guard sheds work. Well
// below the kernel's 200 ms, because the same thread also runs everything else
// in the graph — resampling, mixing, and a Bluetooth sink's encoder — and all of
// it counts toward the same limit while none of it is ours to measure.
inline constexpr std::int64_t kBurstBudgetNs = 60'000'000;  // 60 ms

// Length of the fade applied when processing stops or resumes, so the listener
// hears a fade rather than a step.
inline constexpr std::uint32_t kGuardFadeFrames = 256;  // 5.3 ms at 48 kHz

// RtGuard decides, per block, whether the DSP may run, and smooths the seam when
// that answer changes. One instance per audio callback; not thread-safe except
// for the counters, which are published for logging from another thread.
class RtGuard {
 public:
  // BeginBlock is called at the top of the callback with a monotonic timestamp.
  // Returns false when the DSP must be skipped this block to let the thread
  // reach its next wait alive.
  bool BeginBlock(std::int64_t now_ns);

  // EndBlock records what the block actually cost.
  void EndBlock(std::int64_t now_ns);

  // SmoothTransition fades across a change between processed and passed-through
  // audio. Call it with the block that is about to be handed to the sink,
  // whichever of the two it holds.
  void SmoothTransition(f32* left, f32* right, std::uint32_t frames);

  // Reset clears the state — for a reconfiguration, or a test.
  void Reset();

  // ReliefBlocks is how many blocks have been shed since start-up, and
  // ReliefEvents how many separate bursts caused it. Read from any thread.
  std::uint64_t ReliefBlocks() const {
    return relief_blocks_.load(std::memory_order_relaxed);
  }
  std::uint64_t ReliefEvents() const {
    return relief_events_.load(std::memory_order_relaxed);
  }

 private:
  // NoteMode records the mode of this block and arms a fade when it changed.
  void NoteMode(bool processing);

  std::int64_t block_start_ns_ = 0;
  std::int64_t last_end_ns_ = 0;
  std::int64_t burst_ns_ = 0;
  bool processing_ = true;
  std::uint32_t fade_remaining_ = 0;
  f32 hold_left_ = 0.0f;
  f32 hold_right_ = 0.0f;
  std::atomic<std::uint64_t> relief_blocks_{0};
  std::atomic<std::uint64_t> relief_events_{0};
};

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_RT_GUARD_H_
