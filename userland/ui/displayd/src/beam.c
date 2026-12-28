#include "beam.h"

#define AHEAD 24 /* rows the beam may be nearer than reckoned, and those it covers while a copy begins */
#define BEHIND 6 /* rows it may be further back than reckoned */

/* A frame's length in microseconds and in lines, and a line's share of it. */
static uint64_t period_us(const struct beam *b) {
    return 1000000000ull / b->refresh_mhz;
}

static int32_t lines(const struct beam *b) {
    return b->height + b->height / 24;
}

static bool known(const struct beam *b, uint64_t now_us) {
    return b->vsync_us != 0u && b->refresh_mhz >= 10000u && b->height > 0 && now_us >= b->vsync_us &&
           now_us - b->vsync_us < 5000000u; /* a vsync older than five seconds says nothing: the output changed */
}

int32_t beam_row(const struct beam *b, uint64_t now_us) {
    uint64_t into;
    if (!known(b, now_us)) {
        return INT32_MIN;
    }
    into = (now_us - b->vsync_us) % period_us(b);
    return (int32_t)(into * (uint64_t)lines(b) / period_us(b)) - (lines(b) - b->height);
}

uint32_t beam_wait_us(const struct beam *b, uint64_t now_us, int32_t y, int32_t h) {
    int32_t row = beam_row(b, now_us), end = y + h, until;
    uint64_t line_us_times_lines;
    if (row == INT32_MIN || h <= 0 || row + AHEAD < y || row - BEHIND >= end) {
        return 0;
    }
    /* Inside, or about to be: until it is past the rows, which for rows at the picture's end is the blank. */
    until = end + BEHIND < b->height ? end + BEHIND : b->height;
    if (row >= until) {
        return 0;
    }
    line_us_times_lines = period_us(b);
    return (uint32_t)((uint64_t)(until - row) * line_us_times_lines / (uint64_t)lines(b)) + 1u;
}
