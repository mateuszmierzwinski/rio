#include "hardware.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FIELD 64u

struct list {
    struct hw_line *out;
    uint32_t n;
    uint32_t heading; /* where this kind's heading is, to take it back when the kind is empty */
};

static void add(struct list *l, bool heading, const char *format, ...) __attribute__((format(printf, 3, 4)));
static void add(struct list *l, bool heading, const char *format, ...) {
    va_list args;
    if (l->n == HW_LINES) {
        return;
    }
    va_start(args, format);
    vsnprintf(l->out[l->n].text, HW_LINE, format, args);
    va_end(args);
    l->out[l->n++].heading = heading;
}

static void begin(struct list *l, const char *kind) {
    l->heading = l->n;
    add(l, true, "%s", kind);
}

/* A kind with nothing under it is not shown. */
static void end(struct list *l) {
    if (l->n == l->heading + 1u) {
        l->n = l->heading;
    }
}

/* The next line of text from *at into line, without its end; false at the end. */
static bool next_line(const char *text, size_t *at, char *line, size_t room) {
    size_t len = 0;
    if (text[*at] == '\0') {
        return false;
    }
    while (text[*at] != '\0' && text[*at] != '\n') {
        if (len + 1 < room) {
            line[len++] = text[*at];
        }
        (*at)++;
    }
    *at += text[*at] == '\n' ? 1 : 0;
    line[len] = '\0';
    return true;
}

/* The value after "key<spaces or tabs>:" on the first line that starts with
 * key, into out; false when there is none. */
static bool value_of(const char *text, const char *key, char *out, size_t room) {
    char line[256];
    size_t k = strlen(key);
    for (size_t at = 0; next_line(text, &at, line, sizeof line);) {
        const char *v = line + k;
        if (strncmp(line, key, k) != 0) {
            continue;
        }
        v += strspn(v, " \t");
        if (*v == ':') {
            v += 1 + strspn(v + 1, " \t");
            snprintf(out, room, "%s", v);
            return true;
        }
    }
    return false;
}

static uint32_t lines_starting(const char *text, const char *start) {
    char line[256];
    uint32_t count = 0;
    for (size_t at = 0; next_line(text, &at, line, sizeof line);) {
        count += strncmp(line, start, strlen(start)) == 0 ? 1u : 0u;
    }
    return count;
}

static bool has_device(const struct hw_sources *s, const char *name) {
    size_t len = strlen(name);
    for (const char *at = s->devices; (at = strstr(at, name)) != NULL; at += len) {
        bool starts = at == s->devices || at[-1] == ' ';
        if (starts && (at[len] == ' ' || at[len] == '\0')) {
            return true;
        }
    }
    return false;
}

static void processors(struct list *l, const struct hw_sources *s) {
    char core[FIELD] = "", isa[FIELD] = "";
    uint32_t count = lines_starting(s->cpuinfo, "processor");
    begin(l, "Processor");
    if (count != 0) {
        (void)value_of(s->cpuinfo, "uarch", core, sizeof core);
        (void)value_of(s->cpuinfo, "isa", isa, sizeof isa);
        add(l, false, "%u x %s (%.40s)", count, core[0] != '\0' ? core : "RISC-V core", isa);
    }
    end(l);
}

static void memory(struct list *l, const struct hw_sources *s) {
    char total[FIELD];
    begin(l, "Memory");
    if (value_of(s->meminfo, "MemTotal", total, sizeof total)) {
        add(l, false, "%lu MB of memory", strtoul(total, NULL, 10) / 1024u);
    }
    end(l);
}

static void display(struct list *l, const struct hw_sources *s) {
    char output[FIELD] = "", mode[FIELD] = "";
    begin(l, "Display and graphics");
    if (value_of(s->display, "output", output, sizeof output)) {
        (void)value_of(s->display, "mode", mode, sizeof mode);
        add(l, false, "Display output: %s, %s", output, mode);
    }
    if (has_device(s, "rio-gpu")) {
        add(l, false, "Graphics processor (PowerVR BXE-4-32)");
    }
    if (has_device(s, "video-decoder")) {
        add(l, false, "Video decoder (H.264, H.265)");
    }
    if (has_device(s, "jpeg-decoder")) {
        add(l, false, "JPEG decoder");
    }
    end(l);
}

/* "disk nvme0n1 nvme 128035676160 512 gpt system TS128GMTE110S" */
static void storage(struct list *l, const struct hw_sources *s) {
    char line[256], name[FIELD], bus[FIELD], table[FIELD], where[FIELD], model[FIELD];
    unsigned long long bytes;
    begin(l, "Storage");
    for (size_t at = 0; next_line(s->disks, &at, line, sizeof line);) {
        model[0] = '\0';
        if (sscanf(line, "disk %63s %63s %llu %*u %63s %63s %63[^\n]", name, bus, &bytes, table, where, model) >= 5) {
            add(l, false, "%s: %s, %llu GB (%s)", name, model[0] != '\0' ? model : "disk", bytes / 1000000000ull, bus);
        }
    }
    end(l);
}

/* /proc/net/dev: two heading lines, then "  eth0: ..." */
static void network(struct list *l, const struct hw_sources *s) {
    char line[256], name[FIELD];
    begin(l, "Network");
    for (size_t at = 0; next_line(s->netdev, &at, line, sizeof line);) {
        if (sscanf(line, " %63[a-z0-9]:", name) == 1 && strchr(line, ':') != NULL && strcmp(name, "lo") != 0) {
            add(l, false, "%s: %s", name, strncmp(name, "wlan", 4) == 0 ? "Wi-Fi" : "Ethernet (JH7110 GMAC)");
        }
    }
    if (has_device(s, "bluetooth")) {
        add(l, false, "Bluetooth");
    }
    end(l);
}

/* "2 port 1.2 2550:8761 full wireless" */
static void usb(struct list *l, const struct hw_sources *s) {
    char line[256], port[FIELD], id[FIELD], speed[FIELD], kind[FIELD];
    begin(l, "USB");
    for (size_t at = 0; next_line(s->usb, &at, line, sizeof line);) {
        kind[0] = '\0';
        if (sscanf(line, "%*u port %63s %63s %63s %63[^\n]", port, id, speed, kind) >= 3) {
            add(l, false, "%s  %s, %s speed, port %s", id, kind[0] != '\0' ? kind : "device", speed, port);
        }
    }
    end(l);
}

/* "soc 53943 49942 54059 SoC die (starfive,jh7110-temp)" */
static void sensors(struct list *l, const struct hw_sources *s) {
    char line[256], what[FIELD];
    long now;
    begin(l, "Sensors");
    for (size_t at = 0; next_line(s->sensors, &at, line, sizeof line);) {
        if (sscanf(line, "%*s %ld %*d %*d %63[^\n]", &now, what) == 2) {
            add(l, false, "%s: %ld.%ld C", what, now / 1000, (now % 1000) / 100);
        }
    }
    end(l);
}

/* The buses and ports a program can open, by their device files. */
static void ports(struct list *l, const struct hw_sources *s) {
    static const struct {
        const char *device, *says;
    } known[] = {{"gpio", "GPIO: the 40-pin header's pins"},   {"spidev0.0", "SPI bus 0 (header positions 19, 21, 23, 24)"},
                 {"i2c-0", "I2C bus 0 (header positions 3, 5)"}, {"i2c-2", "I2C bus 2 (camera connector)"},
                 {"i2c-5", "I2C bus 5 (the board's power chip)"}, {"i2c-6", "I2C bus 6 (camera connector)"},
                 {"pwmchip0", "PWM (header positions 32, 33)"},  {"console", "Serial console (header positions 8, 10)"},
                 {"pcm0", "Sound output"},                       {"hid", "Keyboards, mice and controllers"}};
    begin(l, "Ports and buses");
    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++) {
        if (has_device(s, known[i].device)) {
            add(l, false, "%s", known[i].says);
        }
    }
    end(l);
}

uint32_t hardware_list(const struct hw_sources *s, struct hw_line *out) {
    struct list l = {.out = out};
    processors(&l, s);
    memory(&l, s);
    display(&l, s);
    storage(&l, s);
    network(&l, s);
    usb(&l, s);
    ports(&l, s);
    sensors(&l, s);
    return l.n;
}

uint32_t hardware_count(const struct hw_line *lines, uint32_t n) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < n; i++) {
        count += lines[i].heading ? 0u : 1u;
    }
    return count;
}
