/* sysmeter — the machine's state for the panel's meters (plan E4.3): the CPU's
 * busy share from /proc/stat, memory in use from /proc/meminfo, the network's
 * traffic from /proc/net/dev and the SoC's temperature from /proc/thermal.
 * The parsers are pure (and host-tested); sysmeter_sample reads the files.
 * A file that cannot be read or parsed leaves its meter's last value. */
#ifndef DISPLAYD_SYSMETER_H
#define DISPLAYD_SYSMETER_H

#include <stdbool.h>
#include <stdint.h>

#include "desktop.h"

struct sysmeter {
    uint64_t cpu_busy, cpu_total; /* the last sample's, in ticks */
    uint64_t net_bytes;           /* received and sent, every interface but lo */
    double net_at;                /* when net_bytes was read, seconds */
    bool primed;                  /* a first sample was taken: rates can be told */
};

/* The first "cpu " line's busy and total ticks (busy: all but idle and iowait). */
bool sysmeter_parse_cpu(const char *stat, uint64_t *busy, uint64_t *total);

/* Memory in use, percent of MemTotal (MemTotal - MemAvailable). */
bool sysmeter_parse_memory(const char *meminfo, uint32_t *percent);

/* Bytes received and sent by every interface but lo. */
bool sysmeter_parse_network(const char *netdev, uint64_t *bytes);

/* Whether a sound server holds the playback area: minikern's /proc/areas
 * line for it says how many have it mapped. False when the line is missing. */
bool sysmeter_parse_sound(const char *areas, bool *serving);

/* temp_millidegrees, from minikern's /proc/thermal. */
bool sysmeter_parse_temperature(const char *thermal, int32_t *millidegrees);

/* The panel's four meters labelled (CPU, RAM, Net, Temp) and emptied. */
void sysmeter_init(struct sysmeter *m, struct panel_state *st);

/* One sample, at time `now` (seconds), pushed onto each meter's history. */
void sysmeter_sample(struct sysmeter *m, struct panel_state *st, double now);

#endif
