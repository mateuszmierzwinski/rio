#include "stats.h"

#include <stdio.h>

#define MS_A_MINUTE 60000
#define CHARACTERS_A_WORD 5

uint32_t stats_wpm(uint32_t hits, int64_t ms) {
    uint64_t wpm;
    if (ms <= 0) {
        return 0;
    }
    wpm = (uint64_t)hits * MS_A_MINUTE / CHARACTERS_A_WORD / (uint64_t)ms;
    return wpm > STATS_WPM_MOST ? STATS_WPM_MOST : (uint32_t)wpm;
}

uint32_t stats_accuracy(uint32_t hits, uint32_t misses) {
    uint64_t struck = (uint64_t)hits + misses;
    return struck != 0 ? (uint32_t)((uint64_t)hits * 100u / struck) : 0;
}

bool stats_passed(uint32_t accuracy, uint32_t wpm, uint32_t wanted_wpm) {
    return accuracy >= STATS_PASS_ACCURACY && wpm >= wanted_wpm;
}

uint32_t stats_stars(uint32_t accuracy, uint32_t wpm, uint32_t wanted_wpm) {
    if (!stats_passed(accuracy, wpm, wanted_wpm)) {
        return 0;
    }
    if (accuracy >= 99u && wpm >= wanted_wpm + 10u) {
        return 3;
    }
    return accuracy >= 97u && wpm >= wanted_wpm + 5u ? 2 : 1;
}

void stats_clock(int64_t ms, char *out) {
    int64_t seconds = ms > 0 ? ms / 1000 : 0;
    if (seconds > 99 * 60 + 59) {
        seconds = 99 * 60 + 59;
    }
    snprintf(out, STATS_CLOCK_ROOM, "%d:%02d", (int)(seconds / 60), (int)(seconds % 60));
}
