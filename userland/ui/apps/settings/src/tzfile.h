/* tzfile — the computer's time zone as the file every program reads,
 * /etc/localtime (TZif, RFC 8536), made here from a short table of zones:
 * RIO ships no zone database.
 *
 * A file holds the zone's standard time, the moments its clocks change in
 * the years TZFILE_FROM..TZFILE_TO, and at its end the rule as a POSIX TZ
 * string, which both C libraries and Go follow for the years after. Pure. */
#ifndef RIO_SETTINGS_TZFILE_H
#define RIO_SETTINGS_TZFILE_H

#include <stddef.h>
#include <stdint.h>

#define TZFILE_PATH "/etc/localtime"
#define TZFILE_FROM 2024
#define TZFILE_TO 2045
#define TZFILE_BYTES 2048u /* room for any zone's file */

/* When clocks change: the `week`th `weekday` (0 Sunday; week 5: the last)
 * of `month` (1..12), at `hour` by the clock then shown. */
struct tz_change {
    uint8_t month, week, weekday, hour;
};

struct tz_zone {
    const char *title;        /* for a person: "Eastern Time (New York)" */
    const char *posix;        /* the rule, as the file's last line */
    int32_t std_off, dst_off; /* seconds east of UTC; equal: no summer time */
    const char *std_name, *dst_name;
    struct tz_change to_dst, to_std;
};

/* The zones, UTC first, and how many. */
const struct tz_zone *tzfile_zones(uint32_t *count);

/* The second (since 1970, UTC) clocks change by `c` in `year`, when the
 * clock before the change is `off` seconds east of UTC. */
int64_t tzfile_change_at(int32_t year, struct tz_change c, int32_t off);

/* The file's bytes for a zone, into out (room TZFILE_BYTES): how many. */
size_t tzfile_make(const struct tz_zone *z, uint8_t *out);

/* Which zone a file's n bytes are (by the rule at its end): its place in
 * tzfile_zones, or 0 (UTC) for none of them, a file cut short, or no file. */
uint32_t tzfile_which(const uint8_t *file, size_t n);

#endif
