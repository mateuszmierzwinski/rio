#include "facts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

bool facts_value(const char *text, const char *key, char *out, size_t room) {
    size_t len = strlen(key);
    for (const char *line = text; line != NULL && *line != '\0'; line = strchr(line, '\n'), line += line != NULL) {
        if (strncmp(line, key, len) == 0 && line[len] == ':') {
            const char *from = line + len + 1u;
            size_t n = 0;
            from += strspn(from, " \t");
            n = strcspn(from, "\n");
            snprintf(out, room, "%.*s", (int)(n < room ? n : room - 1u), from);
            return true;
        }
    }
    return false;
}

void facts_size(uint64_t bytes, char *out, size_t room) {
    static const char *const unit[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    uint32_t u = 0;
    uint64_t whole = bytes, rest = 0;
    while (whole >= 1024u && u < 4u) {
        rest = whole % 1024u, whole /= 1024u, u++;
    }
    if (u >= 3u) {
        snprintf(out, room, "%llu.%llu %s", (unsigned long long)whole, (unsigned long long)(rest * 10u / 1024u), unit[u]);
    } else {
        snprintf(out, room, "%llu %s", (unsigned long long)whole, unit[u]);
    }
}

int32_t facts_share(uint64_t used, uint64_t total) {
    uint64_t one = total / 100u != 0 ? total / 100u : 1u; /* a percent of the whole, at least 1 */
    uint64_t share = total == 0 ? 0 : used / one;
    return share > 100u ? 100 : (int32_t)share;
}

void facts_refresh(const char *millihertz, char *out, size_t room) {
    char *end = NULL;
    unsigned long v = strtoul(millihertz, &end, 10);
    if (end == millihertz || (*end != '\0' && *end != '\n') || v == 0 || v > 1000000u) {
        snprintf(out, room, "unknown");
        return;
    }
    snprintf(out, room, "%lu.%03lu Hz", v / 1000u, v % 1000u);
}

/* A meminfo line's number of kibibytes as bytes; 0 when it is not there. */
static uint64_t meminfo_bytes(const char *meminfo, const char *key) {
    char v[32];
    return facts_value(meminfo, key, v, sizeof v) ? strtoull(v, NULL, 10) * 1024u : 0u;
}

/* The smaller of what a part claims and what is left to claim: text that
 * claims more than the total must not make the parts exceed it. */
static uint64_t part_of(uint64_t claim, uint64_t *left) {
    uint64_t take = claim < *left ? claim : *left;
    *left -= take;
    return take;
}

void facts_memory(const char *meminfo, struct memory_facts *out) {
    uint64_t left = meminfo_bytes(meminfo, "MemTotal");
    *out = (struct memory_facts){.total = left};
    out->free = part_of(meminfo_bytes(meminfo, "MemFree"), &left);
    out->cached = part_of(meminfo_bytes(meminfo, "Cached"), &left);
    out->dirty = part_of(meminfo_bytes(meminfo, "Dirty"), &left);
    out->devices = part_of(meminfo_bytes(meminfo, "Areas") + meminfo_bytes(meminfo, "ContigFree"), &left);
    out->used = left;
    out->available = meminfo_bytes(meminfo, "MemAvailable");
    out->available = out->available > out->total ? out->total : out->available;
    out->swap_total = meminfo_bytes(meminfo, "SwapTotal");
    out->swap_free = meminfo_bytes(meminfo, "SwapFree");
}

uint32_t facts_processors(const char *cpuinfo) {
    uint32_t n = 0;
    for (const char *line = cpuinfo; line != NULL && *line != '\0'; line = strchr(line, '\n'), line += line != NULL) {
        n += strncmp(line, "processor", 9) == 0 ? 1u : 0u;
    }
    return n;
}

void facts_build_time(uint64_t build, char *out, size_t room) {
    time_t when = (time_t)build;
    struct tm tm;
    if (build == 0 || gmtime_r(&when, &tm) == NULL || strftime(out, room, "%Y-%m-%d %H:%M UTC", &tm) == 0) {
        snprintf(out, room, "not stamped");
    }
}
