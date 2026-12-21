#include "kernel/drm_calls.h"

#include "kernel/procfs.h"
#include "lib/kfmt.h"

#define DRM_NRS 256u

/* Per request number; written under the kernel lock, as every request runs. */
static struct {
    uint64_t calls, ns, max_ns;
} by_nr[DRM_NRS];

void drm_calls_count(uint32_t nr, uint64_t ns) {
    if (nr >= DRM_NRS) {
        return;
    }
    by_nr[nr].calls++;
    by_nr[nr].ns += ns;
    by_nr[nr].max_ns = ns > by_nr[nr].max_ns ? ns : by_nr[nr].max_ns;
}

/* One line a request number used: count, average and worst in microseconds. */
static uint32_t calls_file(char *out, uint32_t room) {
    uint32_t at = 0;
    for (uint32_t nr = 0; nr < DRM_NRS && at < room; nr++) {
        if (by_nr[nr].calls == 0u) {
            continue;
        }
        size_t n = kfmt_snprintf(out + at, room - at, "0x%02x: %llu calls, avg %llu us, max %llu us\n", nr,
                                 (unsigned long long)by_nr[nr].calls,
                                 (unsigned long long)(by_nr[nr].ns / by_nr[nr].calls / 1000u),
                                 (unsigned long long)(by_nr[nr].max_ns / 1000u));
        at += n < room - at ? (uint32_t)n : room - at;
    }
    return at;
}

int drm_calls_install(void) {
    return procfs_add("/proc/drmcalls", calls_file);
}
