#include "core/pcmcheck.h"

bool pcmcheck_shape_fits(uint32_t period_frames, uint32_t periods) {
    return period_frames >= PCMCHECK_PERIOD_FRAMES_MIN && period_frames <= PCMCHECK_PERIOD_FRAMES_MAX &&
           periods >= PCMCHECK_PERIODS_MIN && periods <= PCMCHECK_PERIODS_MAX;
}

uint64_t pcmcheck_ring_bytes(uint32_t period_frames, uint32_t periods) {
    if (!pcmcheck_shape_fits(period_frames, periods)) {
        return 0;
    }
    return (uint64_t)period_frames * periods * PCMCHECK_FRAME_BYTES;
}

/* |a - b| within a thousandth of b. */
static bool within_a_thousandth(uint64_t a, uint64_t b) {
    return (a > b ? a - b : b - a) * 1000u <= b;
}

bool pcmcheck_divider_for(uint64_t clock_hz, uint32_t counts, uint32_t rate, uint32_t max,
                          uint32_t *divider) {
    uint64_t per_frame = (uint64_t)counts * rate;
    uint64_t times;
    if (per_frame == 0 || max == 0) {
        return false;
    }
    times = (clock_hz + per_frame / 2u) / per_frame;
    if (times == 0 || times > max || !within_a_thousandth(clock_hz / ((uint64_t)counts * times), rate)) {
        return false;
    }
    *divider = (uint32_t)times;
    return true;
}

bool pcmcheck_offset_in_ring(uint64_t offset, uint64_t ring_bytes) {
    return offset < ring_bytes;
}
