#include "pages.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

const char *pages_name(enum pages_tab tab) {
    static const char *const names[PAGES] = {"Applications", "Processes",  "Performance", "Memory",
                                             "Temperatures", "Networking", "Partitions",  "Ports"};
    return tab < PAGES ? names[tab] : "";
}

/* ── figures as text ───────────────────────────────────────────────────── */

/* n with a comma between each three digits; `to` holds 32 bytes. */
static void grouped(uint64_t n, char *to) {
    char digits[24];
    int length = snprintf(digits, sizeof digits, "%llu", (unsigned long long)n);
    int at = 0;
    for (int i = 0; i < length; i++) {
        if (i > 0 && (length - i) % 3 == 0) {
            to[at++] = ',';
        }
        to[at++] = digits[i];
    }
    to[at] = '\0';
}

void pages_kilobytes(uint64_t kb, char *to) {
    grouped(kb, to);
    strcat(to, " K");
}

void pages_bytes(uint64_t bytes, char *to) {
    static const char *const unit[] = {"KiB", "MiB", "GiB", "TiB"};
    double v = (double)bytes;
    uint32_t u = 0;
    if (bytes < 1024u) {
        snprintf(to, 32, "%llu B", (unsigned long long)bytes);
        return;
    }
    for (v /= 1024.0; v >= 1024.0 && u < 3u; u++) {
        v /= 1024.0;
    }
    snprintf(to, 32, "%.1f %s", v, unit[u]);
}

void pages_uptime(uint64_t seconds, char *to) {
    unsigned long long days = seconds / 86400u;
    unsigned h = (unsigned)(seconds % 86400u / 3600u), m = (unsigned)(seconds % 3600u / 60u);
    unsigned sec = (unsigned)(seconds % 60u);
    if (days > 0) {
        snprintf(to, 32, "%llud %02u:%02u:%02u", days, h, m, sec);
    } else {
        snprintf(to, 32, "%02u:%02u:%02u", h, m, sec);
    }
}

void pages_degrees(int32_t millidegrees, char *to) {
    snprintf(to, 32, "%.1f \u00b0C", (double)millidegrees / 1000.0);
}

/* ── a chart's past ────────────────────────────────────────────────────── */

void pages_history_push(struct pages_history *h, uint16_t value) {
    if (h->count == PAGES_HISTORY) {
        memmove(h->value, h->value + 1, (PAGES_HISTORY - 1u) * sizeof h->value[0]);
        h->count--;
    }
    h->value[h->count++] = value;
}

uint16_t pages_history_peak(const struct pages_history *h, uint16_t floor) {
    uint16_t peak = floor;
    for (uint32_t i = 0; i < h->count; i++) {
        peak = h->value[i] > peak ? h->value[i] : peak;
    }
    return peak;
}

/* ── tables ────────────────────────────────────────────────────────────── */

static void begin(struct pages_table *t, const struct pages_column *column, uint32_t columns) {
    t->columns = columns;
    t->rows = 0;
    t->sorted = PAGES_NOT_SORTED, t->sorted_reversed = false;
    memcpy(t->column, column, columns * sizeof column[0]);
}

/* The next row's cells, or NULL when the table is full. */
static char (*a_row(struct pages_table *t, uint32_t key))[PAGES_CELL] {
    if (t->rows == PAGES_ROWS) {
        return NULL;
    }
    t->key[t->rows] = key;
    memset(t->cell[t->rows], 0, sizeof t->cell[0]);
    return t->cell[t->rows++];
}

static void put(char *cell, const char *text) {
    snprintf(cell, PAGES_CELL, "%s", text);
}

void pages_applications(const struct procfacts_window *window, uint32_t count, struct pages_table *t) {
    static const struct pages_column columns[] = {{"Task", 640, false}, {"PID", 160, true}, {"Status", 200, false}};
    begin(t, columns, 3);
    for (uint32_t i = 0; i < count; i++) {
        char (*cell)[PAGES_CELL] = a_row(t, window[i].number);
        if (cell == NULL) {
            return;
        }
        put(cell[0], window[i].title);
        if (window[i].pid != 0) {
            snprintf(cell[1], PAGES_CELL, "%u", window[i].pid);
        }
        put(cell[2], "Running");
    }
}

void pages_temperatures(const struct procfacts_sensor *sensor, uint32_t count, struct pages_table *t) {
    static const struct pages_column columns[] = {{"Sensor", 460, false}, {"Name", 130, false}, {"Now", 140, true},
                                                  {"Lowest", 140, true},  {"Highest", 140, true}};
    begin(t, columns, 5);
    for (uint32_t i = 0; i < count; i++) {
        char (*cell)[PAGES_CELL] = a_row(t, i + 1u);
        if (cell == NULL) {
            return;
        }
        put(cell[0], sensor[i].what);
        put(cell[1], sensor[i].name);
        pages_degrees(sensor[i].now, cell[2]);
        pages_degrees(sensor[i].lowest, cell[3]);
        pages_degrees(sensor[i].highest, cell[4]);
    }
}

/* -1, 0 or 1 as a is before, level with or after b. */
static int order_of(uint64_t a, uint64_t b) {
    return a < b ? -1 : a > b;
}

/* How p stands to q by one column, in that column's own way: names from A to
 * Z whatever their case, pid and user upward, the other numbers the largest first. */
static int by_column(const struct sysarea_process *p, const struct sysarea_process *q, uint32_t column) {
    switch (column) {
    case 0: return strcasecmp(p->name, q->name);
    case 1: return order_of(p->pid, q->pid);
    case 2: return order_of(p->uid, q->uid);
    case 3: return order_of(q->fds, p->fds);
    case 4: return order_of(q->memory_kb, p->memory_kb);
    default: return order_of(q->cpu_permille, p->cpu_permille);
    }
}

/* Whether p comes before q: by the column chosen (reversed or not), then the
 * busier, then the larger, then by pid, so that level rows never trade places. */
static bool comes_before(const struct sysarea_process *p, const struct sysarea_process *q, struct pages_sort sort) {
    int chosen = by_column(p, q, sort.column);
    if (chosen != 0) {
        return sort.reversed ? chosen > 0 : chosen < 0;
    }
    if (p->cpu_permille != q->cpu_permille) {
        return p->cpu_permille > q->cpu_permille;
    }
    return p->memory_kb != q->memory_kb ? p->memory_kb > q->memory_kb : p->pid < q->pid;
}

/* The processes put in order: each taken in turn and moved up past those it comes before. */
static void put_in_order(const struct sysarea_process **order, uint32_t n, struct pages_sort sort) {
    for (uint32_t i = 1; i < n; i++) {
        const struct sysarea_process *moved = order[i];
        uint32_t at = i;
        for (; at > 0 && comes_before(moved, order[at - 1u], sort); at--) {
            order[at] = order[at - 1u];
        }
        order[at] = moved;
    }
}

struct pages_sort pages_sort_pressed(struct pages_sort now, uint32_t column) {
    return (struct pages_sort){column, now.column == column && !now.reversed};
}

static void a_process(const struct sysarea_process *p, pages_user_fn user, struct pages_table *t) {
    char (*cell)[PAGES_CELL] = a_row(t, p->pid);
    const char *name = user != NULL ? user(p->uid) : NULL;
    if (cell == NULL) {
        return;
    }
    put(cell[0], p->name);
    snprintf(cell[1], PAGES_CELL, "%u", p->pid);
    if (name != NULL) {
        put(cell[2], name);
    } else {
        snprintf(cell[2], PAGES_CELL, "%u", p->uid);
    }
    snprintf(cell[3], PAGES_CELL, "%u", p->fds);
    pages_kilobytes(p->memory_kb, cell[4]);
    snprintf(cell[5], PAGES_CELL, "%u.%u%%", p->cpu_permille / 10u, p->cpu_permille % 10u);
}

void pages_processes(const struct sysarea_picture *p, pages_user_fn user, struct pages_sort sort, struct pages_table *t) {
    static const struct pages_column columns[] = {{"Process Name", 300, false}, {"PID", 110, true},
                                                  {"User Name", 190, false},    {"Files", 100, true},
                                                  {"Mem Usage", 180, true},     {"CPU", 120, true}};
    const struct sysarea_process *order[SYSAREA_PROCESSES];
    begin(t, columns, 6);
    for (uint32_t i = 0; i < p->nprocesses; i++) {
        order[i] = &p->process[i];
    }
    t->sorted = sort.column < t->columns ? sort.column : PAGES_BY_CPU;
    t->sorted_reversed = sort.reversed;
    put_in_order(order, p->nprocesses, (struct pages_sort){t->sorted, sort.reversed});
    for (uint32_t i = 0; i < p->nprocesses; i++) {
        a_process(order[i], user, t);
    }
}

static void an_interface(const struct procfacts_interface *nic, const struct pages_address *a, struct pages_table *t) {
    char (*cell)[PAGES_CELL] = a_row(t, 0);
    if (cell == NULL) {
        return;
    }
    put(cell[0], nic->name);
    put(cell[1], a->ip);
    put(cell[2], a->mac);
    put(cell[3], a->up ? "Active" : "Not active");
    pages_bytes(nic->rx_bytes, cell[4]);
    pages_bytes(nic->tx_bytes, cell[5]);
}

void pages_networking(const struct procfacts_interface *nic, const struct pages_address *address, uint32_t count,
                      struct pages_table *t) {
    static const struct pages_column columns[] = {{"Interface", 150, false}, {"IP Address", 200, false},
                                                  {"MAC", 220, false},       {"State", 130, false},
                                                  {"RX", 150, true},         {"TX", 150, true}};
    begin(t, columns, 6);
    for (uint32_t pass = 0; pass < 2u; pass++) {
        for (uint32_t i = 0; i < count; i++) {
            if (address[i].up == (pass == 0)) {
                an_interface(&nic[i], &address[i], t);
            }
        }
    }
}

static void a_volume(const struct procfacts_volume *v, uint64_t free_bytes, struct pages_table *t) {
    char (*cell)[PAGES_CELL] = a_row(t, 0);
    if (cell == NULL) {
        return;
    }
    put(cell[0], v->device);
    put(cell[1], v->at);
    put(cell[2], v->type);
    snprintf(cell[3], PAGES_CELL, "%.1f", (double)v->bytes / (double)(1u << 30));
    if (free_bytes != UINT64_MAX) {
        snprintf(cell[4], PAGES_CELL, "%.1f", (double)free_bytes / (double)(1u << 30));
        snprintf(cell[5], PAGES_CELL, "%u%%", v->bytes == 0 ? 0u : (unsigned)(free_bytes * 100u / v->bytes));
    }
}

void pages_partitions(const struct procfacts_volume *volume, const uint64_t *free_bytes, uint32_t count,
                      struct pages_table *t) {
    static const struct pages_column columns[] = {{"Partition", 200, false}, {"Mount Point", 240, false},
                                                  {"Filesystem", 150, false}, {"Size GiB", 140, true},
                                                  {"Free GiB", 140, true},    {"Free %", 130, true}};
    begin(t, columns, 6);
    for (uint32_t i = 0; i < count; i++) {
        a_volume(&volume[i], free_bytes[i], t);
    }
}

static void some_sockets(const char *protocol, const struct procfacts_socket *s, uint32_t count, struct pages_table *t) {
    for (uint32_t i = 0; i < count; i++) {
        char (*cell)[PAGES_CELL] = a_row(t, 0);
        if (cell == NULL) {
            return;
        }
        put(cell[0], protocol);
        put(cell[1], s[i].local);
        put(cell[2], s[i].remote);
        put(cell[3], s[i].state);
        snprintf(cell[4], PAGES_CELL, "%u", s[i].uid);
    }
}

void pages_ports(const struct procfacts_socket *tcp, uint32_t tcps, const struct procfacts_socket *udp, uint32_t udps,
                 struct pages_table *t) {
    static const struct pages_column columns[] = {{"Proto", 100, false},
                                                  {"Local Address", 300, false},
                                                  {"Foreign Address", 300, false},
                                                  {"State", 190, false},
                                                  {"User", 110, true}};
    begin(t, columns, 5);
    some_sockets("tcp", tcp, tcps, t);
    some_sockets("udp", udp, udps, t);
}
