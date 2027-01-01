#include "sysmeter.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <inttypes.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define NET_FULL_BYTES_PER_S 12500000.0 /* 100 Mbit/s, the bridge's link: a full bar */
#define TEMP_LOW 30000                  /* millidegrees at an empty bar */
#define TEMP_HIGH 90000                 /* and at a full one */

enum { METER_CPU, METER_RAM, METER_NET, METER_TEMP };

bool sysmeter_parse_cpu(const char *stat, uint64_t *busy, uint64_t *total) {
    unsigned long long v[8] = {0};
    if (strncmp(stat, "cpu ", 4) != 0 ||
        sscanf(stat + 4, "%llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6],
               &v[7]) < 4) {
        return false;
    }
    *total = 0;
    for (int i = 0; i < 8; i++) {
        *total += v[i];
    }
    *busy = *total - v[3] - v[4]; /* idle, iowait */
    return true;
}

/* The number after `key` in a "Key: value kB" listing. */
static bool field(const char *text, const char *key, uint64_t *value) {
    const char *at = strstr(text, key);
    char *end;
    if (at == NULL) {
        return false;
    }
    *value = strtoull(at + strlen(key), &end, 10);
    return end != at + strlen(key);
}

bool sysmeter_parse_memory(const char *meminfo, uint32_t *percent) {
    uint64_t total, available;
    if (!field(meminfo, "MemTotal:", &total) || !field(meminfo, "MemAvailable:", &available) || total == 0 ||
        available > total) {
        return false;
    }
    *percent = (uint32_t)((total - available) * 100u / total);
    return true;
}

/* One interface line of /proc/net/dev: its received and sent bytes, false for
 * lo and for a line that is no interface's. */
static bool interface_bytes(const char *line, uint64_t *bytes) {
    char name[32];
    unsigned long long rx, skip, tx;
    if (sscanf(line, " %31[^:]: %llu %llu %llu %llu %llu %llu %llu %llu %llu", name, &rx, &skip, &skip, &skip, &skip,
               &skip, &skip, &skip, &tx) != 10) {
        return false;
    }
    *bytes = strcmp(name, "lo") == 0 ? 0u : rx + tx;
    return true;
}

bool sysmeter_parse_network(const char *netdev, uint64_t *bytes) {
    bool any = false;
    *bytes = 0;
    for (const char *line = netdev; line != NULL && *line != '\0';) {
        const char *next = strchr(line, '\n');
        uint64_t b;
        if (interface_bytes(line, &b)) {
            *bytes += b, any = true;
        }
        line = next != NULL ? next + 1 : NULL;
    }
    return any;
}

bool sysmeter_parse_temperature(const char *thermal, int32_t *millidegrees) {
    uint64_t v;
    if (!field(thermal, "temp_millidegrees:", &v) || v > 200000u) {
        return false;
    }
    *millidegrees = (int32_t)v;
    return true;
}

void sysmeter_init(struct sysmeter *m, struct panel_state *st) {
    static const char *const labels[PANEL_METERS] = {"CPU", "RAM", "Net", "Temp"};
    memset(m, 0, sizeof *m);
    for (uint32_t i = 0; i < PANEL_METERS; i++) {
        memset(&st->meter[i], 0, sizeof st->meter[i]);
        st->meter[i].label = labels[i];
    }
}

/* A file read whole into buf (cut to room - 1), ended: false when unreadable. */
static bool read_file(const char *path, char *buf, size_t room) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd >= 0 ? read(fd, buf, room - 1u) : -1;
    if (fd >= 0) {
        close(fd);
    }
    buf[n > 0 ? n : 0] = '\0';
    return n > 0;
}

static void push(struct panel_meter *m, uint32_t value) {
    memmove(m->bar, m->bar + 1, PANEL_METER_BARS - 1u);
    m->bar[PANEL_METER_BARS - 1u] = (uint8_t)(value > 100u ? 100u : value);
}

static void sample_cpu(struct sysmeter *m, struct panel_state *st, const char *text) {
    uint64_t busy, total;
    if (!sysmeter_parse_cpu(text, &busy, &total)) {
        return;
    }
    if (m->primed && total > m->cpu_total) {
        push(&st->meter[METER_CPU], (uint32_t)((busy - m->cpu_busy) * 100u / (total - m->cpu_total)));
    }
    m->cpu_busy = busy, m->cpu_total = total;
}

static void sample_net(struct sysmeter *m, struct panel_state *st, const char *text, double now) {
    uint64_t bytes;
    if (!sysmeter_parse_network(text, &bytes)) {
        return;
    }
    if (m->primed && now > m->net_at && bytes >= m->net_bytes) {
        double rate = (double)(bytes - m->net_bytes) / (now - m->net_at);
        push(&st->meter[METER_NET], (uint32_t)(rate * 100.0 / NET_FULL_BYTES_PER_S + 0.5));
    }
    m->net_bytes = bytes, m->net_at = now;
}

#define SOUND_AREA "core.servers.audio.playback "

bool sysmeter_parse_sound(const char *areas, bool *serving) {
    const char *line = strstr(areas, SOUND_AREA), *end, *mapped;
    unsigned n = 0;
    if (line == NULL || (line != areas && line[-1] != '\n')) {
        return false;
    }
    end = strchr(line, '\n');
    mapped = strstr(line, " mapped");
    if (mapped == NULL || (end != NULL && mapped > end)) {
        return false;
    }
    while (mapped > line && mapped[-1] >= '0' && mapped[-1] <= '9') {
        mapped--;
    }
    if (sscanf(mapped, "%u mapped", &n) != 1) {
        return false;
    }
    *serving = n > 0;
    return true;
}

/* The first interface that is up, not the loopback, with an IPv4 address:
 * "eth0  192.168.86.20" into st, or that there is none. */
static void sample_address(struct panel_state *st) {
    struct ifaddrs *all = NULL;
    char ip[INET_ADDRSTRLEN];
    st->net_up = false;
    snprintf(st->net_text, sizeof st->net_text, "Network: no address");
    if (getifaddrs(&all) != 0) {
        return;
    }
    for (const struct ifaddrs *a = all; a != NULL && !st->net_up; a = a->ifa_next) {
        if (a->ifa_addr != NULL && a->ifa_addr->sa_family == AF_INET && (a->ifa_flags & IFF_UP) != 0 &&
            (a->ifa_flags & IFF_LOOPBACK) == 0 &&
            inet_ntop(AF_INET, &((const struct sockaddr_in *)(const void *)a->ifa_addr)->sin_addr, ip, sizeof ip) != NULL) {
            snprintf(st->net_text, sizeof st->net_text, "%.15s  %s", a->ifa_name, ip);
            st->net_up = true;
        }
    }
    freeifaddrs(all);
}

/* Whether a sound server is running, and the words for it. */
static void sample_sound(struct panel_state *st, const char *areas) {
    bool serving = false;
    st->sound_on = sysmeter_parse_sound(areas, &serving) && serving;
    snprintf(st->sound_text, sizeof st->sound_text, "%s", st->sound_on ? "Sound: on" : "Sound: no sound server running");
}

/* What the Bluetooth service last wrote: whether there is a controller, whether it is on, and the words for it. */
static void sample_bluetooth(struct panel_state *st, const char *status) {
    st->bt_there = btstatus_parse(status, &st->bt);
    st->bt_on = st->bt_there && st->bt.enabled;
    snprintf(st->bt_text, sizeof st->bt_text, "%s", st->bt_on ? "Bluetooth: on" : "Bluetooth: off");
}

/* What the Wi-Fi service last wrote: whether there is a card, whether a network is joined, and the words for it. */
static void sample_wifi(struct panel_state *st, const char *status) {
    st->wifi_there = wifistat_parse(status, strlen(status), &st->wifi);
    st->wifi_on = st->wifi_there && strcmp(st->wifi.state, "joined") == 0;
    if (st->wifi_there && strcmp(st->wifi.state, "hotspot") == 0) {
        snprintf(st->wifi_text, sizeof st->wifi_text, "Hotspot: %.26s (%d)", st->wifi.network, (int)(st->wifi.stations % 100));
    } else if (st->wifi_on) {
        snprintf(st->wifi_text, sizeof st->wifi_text, "Wi-Fi: %.32s", st->wifi.network);
    } else {
        snprintf(st->wifi_text, sizeof st->wifi_text, "%s", st->wifi.off ? "Wi-Fi: off" : "Wi-Fi: not joined");
    }
}

void sysmeter_sample(struct sysmeter *m, struct panel_state *st, double now) {
    static char text[8192];
    uint32_t percent;
    int32_t milli;
    if (read_file("/proc/stat", text, sizeof text)) {
        sample_cpu(m, st, text);
    }
    if (read_file("/proc/meminfo", text, sizeof text) && sysmeter_parse_memory(text, &percent)) {
        push(&st->meter[METER_RAM], percent);
    }
    if (read_file("/proc/net/dev", text, sizeof text)) {
        sample_net(m, st, text, now);
    }
    if (read_file("/proc/thermal", text, sizeof text) && sysmeter_parse_temperature(text, &milli)) {
        push(&st->meter[METER_TEMP], (uint32_t)(milli <= TEMP_LOW ? 0 : (milli - TEMP_LOW) * 100 / (TEMP_HIGH - TEMP_LOW)));
    }
    sample_address(st);
    sample_sound(st, read_file("/proc/areas", text, sizeof text) ? text : "");
    sample_bluetooth(st, read_file("/run/bluetoothd.status", text, sizeof text) ? text : "");
    sample_wifi(st, read_file(WIFI_STATUS_PATH, text, sizeof text) ? text : "");
    m->primed = true;
}
