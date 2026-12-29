#include "procfacts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The line after this one, or NULL at the text's end. */
static const char *next_line(const char *at) {
    const char *end = strchr(at, '\n');
    return end != NULL && end[1] != '\0' ? end + 1 : NULL;
}

/* `text` up to the line's end or `room - 1` characters, without the blanks at either end. */
static void copy_trimmed(char *to, uint32_t room, const char *text) {
    uint32_t n = 0;
    while (*text == ' ' || *text == '\t') {
        text++;
    }
    while (text[n] != '\0' && text[n] != '\n' && n + 1u < room) {
        n++;
    }
    while (n > 0 && (text[n - 1u] == ' ' || text[n - 1u] == '\t')) {
        n--;
    }
    memcpy(to, text, n);
    to[n] = '\0';
}

/* One interface's line: "  eth0: rx_bytes rx_packets errs drop 4 more  tx_bytes tx_packets ...". */
static bool interface_line(const char *line, struct procfacts_interface *out) {
    unsigned long long v[10] = {0};
    char name[sizeof out->name] = "";
    int got = sscanf(line, " %15[^: \n]: %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu", name, &v[0], &v[1],
                     &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9]);
    if (got != 11) {
        return false;
    }
    *out = (struct procfacts_interface){.rx_bytes = v[0], .rx_packets = v[1], .rx_errors = v[2],
                                        .rx_dropped = v[3], .tx_bytes = v[8], .tx_packets = v[9]};
    memcpy(out->name, name, sizeof name);
    return true;
}

uint32_t procfacts_interfaces(const char *netdev, struct procfacts_interface *out, uint32_t room) {
    uint32_t n = 0;
    for (const char *line = netdev; line != NULL && n < room; line = next_line(line)) {
        if (interface_line(line, &out[n])) {
            n++;
        }
    }
    return n;
}

/* Linux's numbers for a TCP socket's state, as /proc/net/tcp prints them. */
static const char *tcp_state(unsigned st) {
    static const char *const names[] = {"",           "ESTABLISHED", "SYN_SENT", "SYN_RECV", "FIN_WAIT1", "FIN_WAIT2",
                                        "TIME_WAIT", "CLOSE",       "CLOSE_WAIT", "LAST_ACK", "LISTEN",    "CLOSING"};
    return st < sizeof names / sizeof names[0] ? names[st] : "";
}

/* "1456A8C0:0016" as 192.168.86.20:22: the address is printed as the word a little-endian machine
 * reads from its four bytes, the port as a number. */
static void address_text(char *to, uint32_t room, unsigned word, unsigned port) {
    snprintf(to, room, "%u.%u.%u.%u:%u", word & 0xffu, (word >> 8) & 0xffu, (word >> 16) & 0xffu, word >> 24,
             port & 0xffffu);
}

static bool socket_line(const char *line, bool tcp, struct procfacts_socket *out) {
    unsigned local = 0, lport = 0, remote = 0, rport = 0, st = 0, uid = 0;
    int got = sscanf(line, " %*u: %8x:%4x %8x:%4x %2x %*x:%*x %*x:%*x %*x %u", &local, &lport, &remote, &rport,
                     &st, &uid);
    if (got != 6) {
        return false;
    }
    address_text(out->local, sizeof out->local, local, lport);
    address_text(out->remote, sizeof out->remote, remote, rport);
    out->state = tcp ? tcp_state(st) : "";
    out->uid = uid;
    return true;
}

uint32_t procfacts_sockets(const char *table, bool tcp, struct procfacts_socket *out, uint32_t room) {
    uint32_t n = 0;
    for (const char *line = table; line != NULL && n < room; line = next_line(line)) {
        if (socket_line(line, tcp, &out[n])) {
            n++;
        }
    }
    return n;
}

/* The text after "key:" on the line that begins with it, or NULL. */
static const char *value_of(const char *text, const char *key) {
    size_t length = strlen(key);
    for (const char *line = text; line != NULL; line = next_line(line)) {
        if (strncmp(line, key, length) == 0 && line[length] == ':') {
            return line + length + 1u;
        }
    }
    return NULL;
}

static bool number_of(const char *text, const char *key, long long *out) {
    const char *v = value_of(text, key);
    char *end = NULL;
    long long n;
    if (v == NULL) {
        return false;
    }
    n = strtoll(v, &end, 10);
    if (end == v) {
        return false;
    }
    *out = n;
    return true;
}

bool procfacts_meminfo(const char *meminfo, const char *key, uint64_t *kb) {
    long long n = 0;
    if (!number_of(meminfo, key, &n) || n < 0) {
        return false;
    }
    *kb = (uint64_t)n;
    return true;
}

/* One volume's line: "nvme0n1p2 xfs ROOT <uuid> <bytes> <mounted at or -> <flags>". */
static bool volume_line(const char *line, struct procfacts_volume *out) {
    unsigned long long bytes = 0;
    int got = sscanf(line, "%23s %11s %23s %*s %llu %47s", out->device, out->type, out->label, &bytes, out->at);
    if (got != 5) {
        return false;
    }
    out->bytes = bytes;
    if (strcmp(out->at, "-") == 0) {
        out->at[0] = '\0';
    }
    if (strcmp(out->label, "-") == 0) {
        out->label[0] = '\0';
    }
    return true;
}

uint32_t procfacts_volumes(const char *text, struct procfacts_volume *out, uint32_t room) {
    uint32_t n = 0;
    for (const char *line = text; line != NULL && n < room; line = next_line(line)) {
        if (volume_line(line, &out[n])) {
            n++;
        }
    }
    return n;
}

static bool sensor_line(const char *line, struct procfacts_sensor *out) {
    int at = 0;
    if (sscanf(line, "%11s %d %d %d %n", out->name, &out->now, &out->lowest, &out->highest, &at) != 4 || at == 0) {
        return false;
    }
    copy_trimmed(out->what, sizeof out->what, line + at);
    return true;
}

uint32_t procfacts_sensors(const char *text, struct procfacts_sensor *out, uint32_t room) {
    uint32_t n = 0;
    for (const char *line = text; line != NULL && n < room; line = next_line(line)) {
        if (sensor_line(line, &out[n])) {
            n++;
        }
    }
    return n;
}

static bool window_line(const char *line, struct procfacts_window *out) {
    int at = 0;
    if (sscanf(line, "%u %u %n", &out->number, &out->pid, &at) != 2 || at == 0 || out->number == 0) {
        return false;
    }
    copy_trimmed(out->title, sizeof out->title, line + at);
    return true;
}

uint32_t procfacts_windows(const char *text, struct procfacts_window *out, uint32_t room) {
    uint32_t n = 0;
    for (const char *line = text; line != NULL && n < room; line = next_line(line)) {
        if (window_line(line, &out[n])) {
            n++;
        }
    }
    return n;
}

/* The value of a /proc/cpuinfo line ("uarch\t\t: sifive,u74-mc") when the line is `key`'s. */
static const char *cpuinfo_value(const char *line, const char *key) {
    size_t length = strlen(key);
    const char *colon;
    if (strncmp(line, key, length) != 0 || (line[length] != '\t' && line[length] != ' ' && line[length] != ':')) {
        return NULL;
    }
    colon = strchr(line, ':');
    return colon != NULL && colon < line + strcspn(line, "\n") ? colon + 1 : NULL;
}

bool procfacts_cpu(const char *cpuinfo, char *name, uint32_t room, uint32_t *count) {
    const char *uarch = NULL, *isa = NULL;
    uint32_t n = 0;
    for (const char *line = cpuinfo; line != NULL; line = next_line(line)) {
        n += cpuinfo_value(line, "processor") != NULL ? 1u : 0u;
        uarch = uarch != NULL ? uarch : cpuinfo_value(line, "uarch");
        isa = isa != NULL ? isa : cpuinfo_value(line, "isa");
    }
    if (n == 0) {
        return false;
    }
    copy_trimmed(name, room, uarch != NULL ? uarch : isa != NULL ? isa : "");
    *count = n;
    return true;
}
