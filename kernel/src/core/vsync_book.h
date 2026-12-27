/* vsync_book — what the display's vsyncs say about the frames and the flips
 * (plan E2.6).
 *
 * Pure, so it is host-tested. The interrupt handler tells it each vsync, with
 * the time and whether the controller still holds a commit, and each flip it
 * commits; the book counts what that means:
 *
 *   - a **lost** vsync is a gap between two of them longer than 1.5 periods,
 *     counted as the frames it covers less one;
 *   - a flip is **taken** when the next vsync finds its commit gone, and
 *     **late** when it is still there — the controller did not latch it.
 */
#ifndef MINIKERN_CORE_VSYNC_BOOK_H
#define MINIKERN_CORE_VSYNC_BOOK_H

#include <stdbool.h>
#include <stdint.h>

struct vsync_book {
    uint64_t period_ns;
    uint64_t last_ns; /* 0: no vsync since the start or the last restart */
    uint64_t vsyncs;
    uint64_t lost;
    uint64_t flips;
    uint64_t taken;
    uint64_t late;
    uint64_t shortest_ns;
    uint64_t longest_ns;
    uint64_t first_lost_ns; /* when the first loss was seen; 0: none */
    uint64_t last_lost_ns;
    bool flip_waiting;
};

/* A book for a mode whose frame lasts `period_ns`. */
void vsync_book_init(struct vsync_book *b, uint64_t period_ns);

/* Forgets the last vsync and any flip in waiting, keeping the counts: after
 * the display was frozen, the gap is not a loss. */
void vsync_book_restart(struct vsync_book *b);

/* A vsync at `now_ns`, with the controller's commit still `pending` or not.
 * Answers how many frame periods passed since the last one (1 when none was
 * lost; 0 for the first, or a time that went backwards). */
uint32_t vsync_book_vsync(struct vsync_book *b, uint64_t now_ns, bool pending);

/* When a vsync made by a timer is due after the one at `last_ns`: a period
 * later, or a period from `now_ns` when that is already past (after a pause
 * the missed ones are not made up in a burst) or when there was none yet. */
uint64_t vsync_book_next_virtual(uint64_t last_ns, uint64_t now_ns, uint64_t period_ns);

/* A flip committed now, to be judged at the next vsync. */
void vsync_book_flip(struct vsync_book *b);

#endif
