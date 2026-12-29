/* sensorlist — the board's temperature sensors as one list (`/proc/sensors`).
 *
 * Each sensor has a short name nothing else has ("soc", "nvme0", "nvme0.1"),
 * what it is in words, its reading now and the lowest and highest seen since
 * boot, all in millidegrees Celsius. A sensor is in the list from its first
 * reading. The text is a line a sensor:
 *
 *     <name> <now> <lowest> <highest> <what it is>
 *
 * Pure: whoever reads the sensors hands the readings over. */
#ifndef MINIKERN_CORE_SENSORLIST_H
#define MINIKERN_CORE_SENSORLIST_H

#include <stdint.h>

#define SENSORLIST_MAX 12u
#define SENSORLIST_NAME 12u
#define SENSORLIST_WHAT 64u

struct sensorlist_entry {
    char name[SENSORLIST_NAME];
    char what[SENSORLIST_WHAT];
    int32_t now, lowest, highest;
};

struct sensorlist {
    struct sensorlist_entry entry[SENSORLIST_MAX];
    uint32_t count;
};

/* A reading of sensor `name`: it becomes the sensor's `now`, and its lowest
 * or highest when it is beyond them. A sensor not seen before is added (its
 * extremes this reading); with the list full it is left out. */
void sensorlist_take(struct sensorlist *l, const char *name, const char *what, int32_t mdeg);

/* The same for a sensor that keeps its own extremes (one sampled more often
 * than it is asked about): all three are taken as given. */
void sensorlist_set(struct sensorlist *l, const char *name, const char *what, int32_t now, int32_t lowest,
                    int32_t highest);

/* The list as text, a line a sensor; how many bytes. A line that does not
 * fit is left out whole. */
uint32_t sensorlist_text(const struct sensorlist *l, char *out, uint32_t room);

#endif
