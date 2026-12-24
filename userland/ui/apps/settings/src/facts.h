/* facts — what System Settings shows is made from what the running system
 * says of itself. The parsers here are pure and total: the text is
 * minikern's /proc, but it is still text somebody else wrote. panes.c reads
 * the files and calls. */
#ifndef RIO_SETTINGS_FACTS_H
#define RIO_SETTINGS_FACTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FACT_LABEL 40u
#define FACT_VALUE 200u /* a path fits: a text field's value is one */
#define FACT_NO_SHARE (-1)

/* The value of "key: value" in `text` (a /proc file of such lines) into out
 * (room `room`), without the newline: true when the key is there at a
 * line's start. */
bool facts_value(const char *text, const char *key, char *out, size_t room);

/* A size as people read it: "64.0 GiB", "511 MiB", "12 KiB", "0 B". */
void facts_size(uint64_t bytes, char *out, size_t room);

/* How much of `total` is `used`, in percent, 0..100 (0 when total is 0). */
int32_t facts_share(uint64_t used, uint64_t total);

/* The display's refresh rate from /proc/display's refresh_mhz ("60000") as
 * "60.000 Hz"; "unknown" for anything that is not a number. */
void facts_refresh(const char *millihertz, char *out, size_t room);

/* How many processors /proc/cpuinfo lists (its "processor" lines). */
uint32_t facts_processors(const char *cpuinfo);

/* A build's time (seconds since 1970, the version's third part) as
 * "2026-12-23 19:40 UTC"; "not stamped" for 0. */
void facts_build_time(uint64_t build, char *out, size_t room);

#endif
