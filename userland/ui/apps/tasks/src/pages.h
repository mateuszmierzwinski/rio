/* pages — what the task manager's tabs show, as text ready to draw (plan
 * E4.20; the tabs of glasstasks, $MONOREPO/src/go/glassui/glasstasks, with
 * Temperatures added and Modules left out: minikern loads none). Pure: a
 * picture and the facts go in, tables of cells and formatted figures come
 * out; nothing here reads a file or draws. */
#ifndef RIO_TASKS_PAGES_H
#define RIO_TASKS_PAGES_H

#include <stdbool.h>
#include <stdint.h>

#include "procfacts.h"
#include "sysarea.h"

enum pages_tab {
    PAGE_APPLICATIONS,
    PAGE_PROCESSES,
    PAGE_PERFORMANCE,
    PAGE_MEMORY,
    PAGE_TEMPERATURES,
    PAGE_NETWORKING,
    PAGE_PARTITIONS,
    PAGE_PORTS,
    PAGES
};

const char *pages_name(enum pages_tab tab);

/* ── figures as text ───────────────────────────────────────────────────── */

/* 206180 as "206,180 K". `to` holds 32 bytes, as for the three below. */
void pages_kilobytes(uint64_t kb, char *to);
/* Bytes with the unit that leaves one to four digits: "0 B", "458.6 MiB", "220.9 GiB". */
void pages_bytes(uint64_t bytes, char *to);
/* Seconds as "41d 08:58:37", or "08:58:37" within the first day. */
void pages_uptime(uint64_t seconds, char *to);
/* 53595 as "53.6 °C". */
void pages_degrees(int32_t millidegrees, char *to);

/* ── a chart's past ────────────────────────────────────────────────────── */

#define PAGES_HISTORY 120u /* samples kept: two minutes at one a second */

struct pages_history {
    uint16_t value[PAGES_HISTORY]; /* oldest first */
    uint32_t count;
};

/* One more sample, the oldest dropped when the history is full. */
void pages_history_push(struct pages_history *h, uint16_t value);
/* The greatest sample kept, at least `floor`. */
uint16_t pages_history_peak(const struct pages_history *h, uint16_t floor);

/* ── tables ────────────────────────────────────────────────────────────── */

#define PAGES_COLUMNS 6u
#define PAGES_ROWS 256u
#define PAGES_CELL 40u

struct pages_column {
    const char *title;
    int32_t share; /* of the table's width, in thousandths */
    bool number;   /* drawn against the column's right edge */
};

struct pages_table {
    uint32_t columns, rows;
    struct pages_column column[PAGES_COLUMNS];
    char cell[PAGES_ROWS][PAGES_COLUMNS][PAGES_CELL];
    uint32_t key[PAGES_ROWS]; /* what a row stands for: a process's pid */
    uint32_t sorted;          /* the column the rows are sorted by, PAGES_NOT_SORTED for a table in its own order */
    bool sorted_reversed;     /* against that column's own way (names A to Z, numbers the largest first) */
};

#define PAGES_NOT_SORTED UINT32_MAX
#define PAGES_BY_CPU 5u /* the Processes table's CPU column: its order when nothing was chosen */

/* How the Processes table is sorted (Matt, 2026-12-29: "sorting by column
 * title clicked"): by a column, in its own way or against it. */
struct pages_sort {
    uint32_t column;
    bool reversed;
};

/* The sort after a press on a column's title: that column in its own way, or
 * the other way round when it is the one sorted by already. */
struct pages_sort pages_sort_pressed(struct pages_sort now, uint32_t column);

/* Each open window: its title, its owner's pid, "Running" (a window that is
 * listed is running). A row's key is the window's number. */
void pages_applications(const struct procfacts_window *window, uint32_t count, struct pages_table *t);

/* Every temperature sensor: what it is, its name, and its reading now, at
 * its lowest and at its highest. A row's key is the sensor's place in the
 * list and one. */
void pages_temperatures(const struct procfacts_sensor *sensor, uint32_t count, struct pages_table *t);

/* A user's name for the Processes tab; NULL: the number is shown. */
typedef const char *(*pages_user_fn)(uint32_t uid);

/* Every process: name, pid, user, open files, memory, processor share; the
 * busiest first, then the largest. */
void pages_processes(const struct sysarea_picture *p, pages_user_fn user, struct pages_sort sort, struct pages_table *t);

/* What the caller found out about an interface beside its counters. */
struct pages_address {
    char ip[20], mac[20];
    bool up;
};

/* Each interface with its address and traffic, those that are up first. */
void pages_networking(const struct procfacts_interface *nic, const struct pages_address *address, uint32_t count,
                      struct pages_table *t);

/* Each volume: device, where it is mounted, its filesystem, size, free space
 * and free share. `free_bytes[i]` is UINT64_MAX for one that is not mounted. */
void pages_partitions(const struct procfacts_volume *volume, const uint64_t *free_bytes, uint32_t count,
                      struct pages_table *t);

/* The sockets, TCP first. */
void pages_ports(const struct procfacts_socket *tcp, uint32_t tcps, const struct procfacts_socket *udp, uint32_t udps,
                 struct pages_table *t);

#endif
