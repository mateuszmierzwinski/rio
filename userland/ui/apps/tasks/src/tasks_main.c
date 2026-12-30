/* rio-tasks — the task manager (plan E4.20): a port of glasstasks
 * ($MONOREPO/src/go/glassui/glasstasks, MIT, Matt Mierzwinski) from Glass UI
 * to RIO's own toolkit. The machine's identity and status above a strip of
 * tabs: every process, the processors' and the memory's load now and over
 * the last two minutes, memory in parts, the temperature, the network's
 * interfaces, the volumes and the sockets. Its figures are a copy of
 * minikern's system-information area once a second, and a few /proc files
 * for what the area does not carry (procfacts.h).
 *
 *   rio-tasks [tab]      tab: applications, processes, performance, memory, temperatures,
 *                        networking, partitions, ports */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netpacket/packet.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/statfs.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#include "core/sysinfo.h"
#include "draw.h"
#include "effects.h"
#include "look.h"
#include "pages.h"
#include "ui.h"
#include "ui_menu.h"

#define START_WIDTH 860
#define START_HEIGHT 580 /* fits a 720-row screen under the desktop's own placing */
#define WIDTH (s.win.canvas.width)
#define HEIGHT (s.win.canvas.height)
#define PAD 12
#define HEAD_Y (UI_CONTENT_TOP + UI_MENU_HEIGHT + 6) /* the identity and the status */
#define HEAD_H 86
#define TABS_Y (HEAD_Y + HEAD_H)
#define TAB_H 26
#define CARD_Y (TABS_Y + TAB_H)
#define FOOT_H 70 /* the action's button and the line of status under the card */
#define BUTTON_W 130
#define BUTTON_H 28
#define WHEEL_UP 8u
#define WHEEL_DOWN 16u
#define ID_EXIT 1u
#define ID_VIEW 10u /* and the PAGES after it */
#define FILE_MAX 16384
#define NICS 8u
#define VOLUMES 16u
#define SOCKETS 128u
#define WINDOWS 32u
#define SENSORS 12u

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    struct ui_menu menu;
    const uint8_t *area; /* /dev/system_info, mapped */
    struct sysarea_picture before, now;
    bool seen;           /* a picture was taken: `now` means something */
    struct pages_history cpu, memory;
    struct procfacts_sensor sensor[SENSORS]; /* every temperature sensor, as last read */
    uint32_t sensors;
    struct pages_history heat[SENSORS]; /* each one's past, in tenths of a degree */
    uint32_t chosen_sensor;    /* the one whose past is charted, by its place and one; 0: the first */
    uint64_t areas_kb, contig_total_kb, contig_free_kb, swap_total_kb, swap_free_kb;
    char cpu_type[48];
    enum pages_tab tab;
    struct pages_table table;  /* the shown tab's, when it is a table */
    uint32_t first[PAGES];     /* each table's first row shown */
    uint32_t chosen_pid;       /* the process picked out; 0: none */
    struct procfacts_window window[WINDOWS]; /* the open windows, as last read */
    uint32_t windows;
    uint32_t chosen_window;    /* the window picked out, by its number; 0: none */
    uint32_t buttons;
    struct pages_sort sort; /* how the Processes table is sorted */
    char said[80];             /* what the last action came to */
} s = {.sort = {PAGES_BY_CPU, false}};

static struct ui_menu_item file_items[] = {{"Exit", ID_EXIT, false}};
static struct ui_menu_item view_items[PAGES];
static struct ui_menu_title titles[] = {{"File", file_items, 1}, {"View", view_items, PAGES}};

/* ── reading ───────────────────────────────────────────────────────────── */

/* A small file whole, as text; false when it cannot be read. */
static bool read_text(const char *path, char *to, size_t room) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t got = 0, n;
    if (fd < 0) {
        return false;
    }
    while ((size_t)got < room - 1u && (n = read(fd, to + got, room - 1u - (size_t)got)) > 0) {
        got += n;
    }
    close(fd);
    to[got] = '\0';
    return got > 0;
}

/* A copy of the area that the kernel was not writing while it was made, decoded. */
static bool take_a_picture(struct sysarea_picture *out) {
    static uint8_t copy[SYSINFO_BYTES];
    const struct sysinfo_header *h = (const struct sysinfo_header *)(const void *)s.area;
    for (int attempt = 0; s.area != NULL && attempt < 8; attempt++) {
        uint32_t began = __atomic_load_n(&h->changes, __ATOMIC_ACQUIRE);
        memcpy(copy, s.area, sizeof copy);
        if ((began & 1u) == 0 && __atomic_load_n(&h->changes, __ATOMIC_ACQUIRE) == began &&
            sysarea_decode(copy, sizeof copy, out)) {
            return true;
        }
        usleep(2000);
    }
    return false;
}

static void read_the_text_facts(void) {
    static char text[FILE_MAX];
    s.sensors = read_text("/proc/sensors", text, sizeof text) ? procfacts_sensors(text, s.sensor, SENSORS) : 0;
    if (s.sensors == 0 && s.now.temp_valid) { /* a kernel without the list: the area's one reading */
        s.sensor[0] = (struct procfacts_sensor){.name = "soc", .what = "SoC die", .now = s.now.temp_millidegrees,
                                                .lowest = s.now.temp_millidegrees, .highest = s.now.temp_millidegrees};
        s.sensors = 1;
    }
    for (uint32_t i = 0; i < s.sensors; i++) {
        pages_history_push(&s.heat[i], (uint16_t)(s.sensor[i].now > 0 ? s.sensor[i].now / 100 : 0));
    }
    if (read_text("/proc/meminfo", text, sizeof text)) {
        (void)procfacts_meminfo(text, "Areas", &s.areas_kb);
        (void)procfacts_meminfo(text, "ContigTotal", &s.contig_total_kb);
        (void)procfacts_meminfo(text, "ContigFree", &s.contig_free_kb);
        (void)procfacts_meminfo(text, "SwapTotal", &s.swap_total_kb);
        (void)procfacts_meminfo(text, "SwapFree", &s.swap_free_kb);
    }
}

/* One more picture, its rates from the one before, and the charts a step on. */
static void sample(void) {
    struct sysarea_picture *fresh = &s.before; /* the older of the two is written over */
    static struct sysarea_picture held;
    if (!take_a_picture(&held)) {
        return;
    }
    *fresh = s.now;
    s.now = held;
    if (s.seen) {
        sysarea_rates(&s.before, &s.now);
    }
    s.seen = true;
    read_the_text_facts();
    pages_history_push(&s.cpu, (uint16_t)s.now.cpu_percent);
    pages_history_push(&s.memory, (uint16_t)(s.now.total_kb == 0 ? 0 : sysarea_used_kb(&s.now) * 100u / s.now.total_kb));
}

static const char *user_name(uint32_t uid) {
    const struct passwd *p = getpwuid(uid);
    return p != NULL ? p->pw_name : NULL;
}

/* What getifaddrs says of the interface `name`: its IPv4 address, its hardware address, whether it runs. */
static void address_of(const struct ifaddrs *all, const char *name, struct pages_address *out) {
    memset(out, 0, sizeof *out);
    for (const struct ifaddrs *a = all; a != NULL; a = a->ifa_next) {
        if (a->ifa_addr == NULL || strcmp(a->ifa_name, name) != 0) {
            continue;
        }
        out->up = (a->ifa_flags & IFF_UP) != 0 && (a->ifa_flags & IFF_RUNNING) != 0;
        if (a->ifa_addr->sa_family == AF_INET) {
            (void)inet_ntop(AF_INET, &((const struct sockaddr_in *)(const void *)a->ifa_addr)->sin_addr, out->ip, sizeof out->ip);
        } else if (a->ifa_addr->sa_family == AF_PACKET) {
            const uint8_t *m = ((const struct sockaddr_ll *)(const void *)a->ifa_addr)->sll_addr;
            snprintf(out->mac, sizeof out->mac, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
        }
    }
}

static void fill_networking(void) {
    static char text[FILE_MAX];
    struct procfacts_interface nic[NICS];
    struct pages_address address[NICS];
    struct ifaddrs *all = NULL;
    uint32_t count = read_text("/proc/net/dev", text, sizeof text) ? procfacts_interfaces(text, nic, NICS) : 0;
    if (getifaddrs(&all) != 0) {
        all = NULL;
    }
    for (uint32_t i = 0; i < count && i < NICS; i++) {
        address_of(all, nic[i].name, &address[i]);
    }
    if (all != NULL) {
        freeifaddrs(all);
    }
    pages_networking(nic, address, count, &s.table);
}

static void fill_partitions(void) {
    static char text[FILE_MAX];
    struct procfacts_volume volume[VOLUMES];
    uint64_t free_bytes[VOLUMES];
    uint32_t count = read_text("/proc/volumes", text, sizeof text) ? procfacts_volumes(text, volume, VOLUMES) : 0;
    for (uint32_t i = 0; i < count; i++) {
        struct statfs f;
        free_bytes[i] = volume[i].at[0] != '\0' && statfs(volume[i].at, &f) == 0 ? (uint64_t)f.f_bavail * (uint64_t)f.f_bsize
                                                                                    : UINT64_MAX;
    }
    pages_partitions(volume, free_bytes, count, &s.table);
}

static void fill_ports(void) {
    static char text[FILE_MAX];
    static struct procfacts_socket tcp[SOCKETS], udp[SOCKETS];
    uint32_t tcps = read_text("/proc/net/tcp", text, sizeof text) ? procfacts_sockets(text, true, tcp, SOCKETS) : 0;
    uint32_t udps = read_text("/proc/net/udp", text, sizeof text) ? procfacts_sockets(text, false, udp, SOCKETS) : 0;
    pages_ports(tcp, tcps, udp, udps, &s.table);
}

static void fill_applications(void) {
    static char text[FILE_MAX];
    s.windows = read_text(WINDOW_LIST_PATH, text, sizeof text) ? procfacts_windows(text, s.window, WINDOWS) : 0;
    pages_applications(s.window, s.windows, &s.table);
}

/* The shown tab's table made again; a tab that is not a table has none. */
static void fill_table(void) {
    s.table.rows = s.table.columns = 0;
    switch (s.tab) {
    case PAGE_APPLICATIONS: fill_applications(); break;
    case PAGE_PROCESSES: pages_processes(&s.now, user_name, s.sort, &s.table); break;
    case PAGE_TEMPERATURES: pages_temperatures(s.sensor, s.sensors, &s.table); break;
    case PAGE_NETWORKING: fill_networking(); break;
    case PAGE_PARTITIONS: fill_partitions(); break;
    case PAGE_PORTS: fill_ports(); break;
    default: break;
    }
}

/* ── drawing ───────────────────────────────────────────────────────────── */

static struct draw pen(void) {
    return (struct draw){&s.win.canvas, &s.font};
}

static struct canvas_rect card(void) {
    return (struct canvas_rect){PAD, CARD_Y, WIDTH - 2 * PAD, HEIGHT - CARD_Y - FOOT_H};
}

static struct canvas_rect button(void) {
    return (struct canvas_rect){WIDTH - PAD - BUTTON_W, HEIGHT - FOOT_H + 8, BUTTON_W, BUTTON_H};
}

/* A name and its value, the name on a tinted field: one line of the head's two blocks. */
static void head_line(int32_t x, int32_t y, int32_t w, const char *name, const char *value) {
    struct draw d = pen();
    canvas_fill_over(d.canvas, (struct canvas_rect){x, y, w, 24}, canvas_rgba(80, 100, 130, 22));
    canvas_fill_over(d.canvas, (struct canvas_rect){x, y, 108, 24}, canvas_rgba(80, 100, 130, 30));
    draw_text(&d, x + 8, y + 17, 14.0f, name, look_grey());
    draw_text(&d, x + 118, y + 17, 14.0f, value, look_ink());
}

/* "minikern version 1.1 (riscv64, rv64gc) #1 SMP" up to its bracket. */
static void kernel_name(char *to, size_t room) {
    size_t n = strcspn(s.now.kernel, "(");
    n = n > 0 && s.now.kernel[n - 1u] == ' ' ? n - 1u : n;
    snprintf(to, room, "%.*s", (int)n, s.now.kernel);
}

static void draw_head(void) {
    struct draw d = pen();
    struct utsname u;
    char kernel[64], uptime[32], cpu[80];
    int32_t half = (WIDTH - 3 * PAD) / 2, right = 2 * PAD + half;
    kernel_name(kernel, sizeof kernel);
    pages_uptime(s.now.sampled_ns / 1000000000ull, uptime);
    snprintf(cpu, sizeof cpu, "%s (%u cores)", s.cpu_type, s.now.ncpus);
    draw_text(&d, PAD, HEAD_Y + 18, 17.0f, "System Identity", look_ink());
    draw_text(&d, right, HEAD_Y + 18, 17.0f, "System Status", look_ink());
    head_line(PAD, HEAD_Y + 28, half, "Kernel", kernel);
    head_line(PAD, HEAD_Y + 54, half, "Architecture", uname(&u) == 0 ? u.machine : "");
    head_line(right, HEAD_Y + 28, half, "CPU Type", cpu);
    head_line(right, HEAD_Y + 54, half, "Current Uptime", uptime);
}

/* Where tab `i` stands in the strip: as wide as its name and a margin. */
static struct canvas_rect tab_rect(uint32_t i) {
    int32_t x = PAD + 6;
    for (uint32_t k = 0; k < i; k++) {
        x += canvas_text_width(&s.font, 14.0f, pages_name((enum pages_tab)k)) + 18 + 2;
    }
    return (struct canvas_rect){x, TABS_Y + 2, canvas_text_width(&s.font, 14.0f, pages_name((enum pages_tab)i)) + 18, TAB_H - 2};
}

static void draw_tabs(void) {
    struct draw d = pen();
    for (uint32_t i = 0; i < PAGES; i++) {
        struct canvas_rect r = tab_rect(i);
        bool shown = i == (uint32_t)s.tab;
        canvas_round_rect(d.canvas, (struct canvas_rect){r.x, r.y, r.w, r.h + 6}, 5,
                          shown ? draw_card() : canvas_rgba(150, 155, 175, 120));
        draw_text(&d, r.x + 9, r.y + 17, 14.0f, pages_name((enum pages_tab)i), shown ? look_ink() : look_grey());
    }
    canvas_round_rect(d.canvas, card(), 6, draw_card());
}

/* A group's lines of a name and a figure, from its box's top. */
static void fact(struct canvas_rect box, uint32_t line, const char *name, const char *value) {
    struct draw d = pen();
    draw_text(&d, box.x, box.y + 14 + (int32_t)line * 18, 14.0f, name, look_ink());
    draw_text(&d, box.x + 120, box.y + 14 + (int32_t)line * 18, 14.0f, value, look_ink());
}

/* A gauge: its group, a bar standing in it, and the figure under the bar. */
static void gauge(struct canvas_rect r, const char *title, uint32_t percent, const char *figure) {
    struct draw d = pen();
    struct canvas_rect box = draw_group(&d, r, title);
    int32_t tall = (box.h - 24) * (int32_t)(percent > 100u ? 100u : percent) / 100;
    canvas_round_rect(d.canvas, (struct canvas_rect){box.x, box.y, box.w, box.h - 22}, 4, canvas_rgba(110, 100, 200, 34));
    canvas_fill(d.canvas, (struct canvas_rect){box.x, box.y + box.h - 22 - (tall < 3 ? 3 : tall), box.w, tall < 3 ? 3 : tall},
                draw_accent());
    draw_text(&d, box.x + (box.w - canvas_text_width(&s.font, 14.0f, figure)) / 2, box.y + box.h - 4, 14.0f, figure, look_ink());
}

/* A chart in its group, scaled to the history's peak rounded up to a step. */
static void history(struct canvas_rect r, const char *title, const struct pages_history *h, uint16_t step, const char *unit,
                    uint16_t divide) {
    struct draw d = pen();
    struct canvas_rect box = draw_group(&d, r, title);
    uint16_t peak = pages_history_peak(h, step);
    uint16_t top = (uint16_t)((peak + step - 1u) / step * step);
    char upper[16], lower[16];
    snprintf(upper, sizeof upper, "%u%s", top / divide, unit);
    snprintf(lower, sizeof lower, "0%s", unit);
    draw_chart(&d, box, h, top, upper, lower);
}

static void performance_totals(struct canvas_rect r) {
    struct draw d = pen();
    struct canvas_rect box = draw_group(&d, r, "Totals");
    char t[64];
    snprintf(t, sizeof t, "%u", s.now.nprocesses);
    fact(box, 0, "Processes", t);
    snprintf(t, sizeof t, "%u", s.now.threads);
    fact(box, 1, "Threads", t);
    snprintf(t, sizeof t, "%u %%", s.now.cpu_percent);
    fact(box, 2, "CPU", t);
    snprintf(t, sizeof t, "%u.%02u  %u.%02u  %u.%02u", s.now.load[0] / 100u, s.now.load[0] % 100u, s.now.load[1] / 100u,
             s.now.load[1] % 100u, s.now.load[2] / 100u, s.now.load[2] % 100u);
    fact(box, 3, "Load", t);
}

static void performance_memory(struct canvas_rect r) {
    struct draw d = pen();
    struct canvas_rect box = draw_group(&d, r, "Physical Memory (K)");
    char t[32];
    pages_kilobytes(s.now.total_kb, t);
    fact(box, 0, "Total", t);
    pages_kilobytes(sysarea_used_kb(&s.now), t);
    fact(box, 1, "Used", t);
    pages_kilobytes(s.now.available_kb, t);
    fact(box, 2, "Available", t);
    pages_kilobytes(s.now.cached_kb, t);
    fact(box, 3, "Cached", t);
}

static void draw_performance(void) {
    struct canvas_rect c = card();
    int32_t x = c.x + 12, w = c.w - 24, chart_h = (c.h - 24 - 104) / 2, half = (w - 12) / 2;
    char mb[32], percent[16];
    snprintf(percent, sizeof percent, "%u %%", s.now.cpu_percent);
    snprintf(mb, sizeof mb, "%llu MB", (unsigned long long)(sysarea_used_kb(&s.now) / 1024u));
    gauge((struct canvas_rect){x, c.y + 8, 90, chart_h}, "CPU Usage", s.now.cpu_percent, percent);
    history((struct canvas_rect){x + 100, c.y + 8, w - 100, chart_h}, "CPU Usage History", &s.cpu, 10, "%", 1);
    gauge((struct canvas_rect){x, c.y + 14 + chart_h, 90, chart_h}, "Mem Usage",
          s.memory.count > 0 ? s.memory.value[s.memory.count - 1u] : 0, mb);
    history((struct canvas_rect){x + 100, c.y + 14 + chart_h, w - 100, chart_h}, "Memory Usage History", &s.memory, 25, "%", 1);
    performance_totals((struct canvas_rect){x, c.y + 22 + 2 * chart_h, half, 100});
    performance_memory((struct canvas_rect){x + half + 12, c.y + 22 + 2 * chart_h, half, 100});
}

/* One part of memory: its name, its bar against the whole, its size and share. */
static void memory_part(struct canvas_rect box, uint32_t line, const char *name, uint64_t kb, uint64_t whole) {
    struct draw d = pen();
    int32_t y = box.y + 4 + (int32_t)line * 28;
    uint32_t permille = whole == 0 ? 0 : (uint32_t)(kb * 1000u / whole);
    char size[32], text[64];
    pages_kilobytes(kb, size);
    snprintf(text, sizeof text, "%s  (%u.%u%%)", size, permille / 10u, permille % 10u);
    draw_text(&d, box.x, y + 14, 14.0f, name, look_ink());
    draw_bar(&d, (struct canvas_rect){box.x + 130, y + 2, box.w - 130 - 210, 16}, permille);
    draw_text(&d, box.x + box.w - 200, y + 14, 14.0f, text, look_ink());
}

static void draw_memory(void) {
    struct draw d = pen();
    struct canvas_rect c = card();
    struct canvas_rect box = draw_group(&d, (struct canvas_rect){c.x + 12, c.y + 8, c.w - 24, 7 * 28 + 34}, "Physical Memory");
    struct canvas_rect swap = draw_group(&d, (struct canvas_rect){c.x + 12, c.y + 8 + 7 * 28 + 44, c.w - 24, 62}, "Swap");
    uint64_t total = s.now.total_kb;
    memory_part(box, 0, "Used", sysarea_used_kb(&s.now), total);
    memory_part(box, 1, "Cached", s.now.cached_kb, total);
    memory_part(box, 2, "Dirty", s.now.dirty_kb, total);
    memory_part(box, 3, "Shared areas", s.areas_kb, total);
    memory_part(box, 4, "Contiguous pool", s.contig_total_kb, total);
    memory_part(box, 5, "of it in use", s.contig_total_kb - (s.contig_free_kb < s.contig_total_kb ? s.contig_free_kb : s.contig_total_kb), total);
    memory_part(box, 6, "Free", s.now.free_kb, total);
    if (s.swap_total_kb == 0) {
        draw_text(&d, swap.x, swap.y + 20, 14.0f, "No swap is set up.", look_grey());
    } else {
        memory_part(swap, 0, "Used", s.swap_total_kb - s.swap_free_kb, s.swap_total_kb);
    }
}

/* Where the shown tab's table lies: the whole card, or its upper part with a chart under it. */
static struct canvas_rect table_rect(void) {
    struct canvas_rect c = card();
    int32_t rows = (int32_t)(s.sensors < 3u ? 3u : s.sensors);
    return s.tab == PAGE_TEMPERATURES ? (struct canvas_rect){c.x, c.y, c.w, DRAW_HEAD + rows * DRAW_ROW + 8} : c;
}

/* The sensor whose past is charted: the one picked out, or the first. */
static uint32_t charted(void) {
    return s.chosen_sensor != 0 && s.chosen_sensor <= s.sensors ? s.chosen_sensor - 1u : 0;
}

/* Every sensor in a table, and under it the past of the one picked out. */
static void draw_temperatures(void) {
    struct draw d = pen();
    struct canvas_rect c = card(), t = table_rect();
    char title[96];
    draw_table(&d, t, &s.table, s.first[s.tab], s.sensors > 0 ? charted() : DRAW_NO_ROW);
    if (s.sensors == 0) {
        draw_text(&d, c.x + 16, t.y + DRAW_HEAD + 18, 14.0f, "No temperature sensor answers.", look_grey());
        return;
    }
    snprintf(title, sizeof title, "Temperature History: %s", s.sensor[charted()].what);
    history((struct canvas_rect){c.x + 12, t.y + t.h + 6, c.w - 24, c.h - t.h - 18}, title, &s.heat[charted()], 250,
            " \u00b0C", 10);
}

/* What is picked out on the shown tab: a process's pid, a window's number; 0: nothing. */
static uint32_t chosen(void) {
    return s.tab == PAGE_PROCESSES ? s.chosen_pid : s.tab == PAGE_APPLICATIONS ? s.chosen_window : 0;
}

static uint32_t chosen_row(void) {
    for (uint32_t i = 0; chosen() != 0 && i < s.table.rows; i++) {
        if (s.table.key[i] == chosen()) {
            return i;
        }
    }
    return DRAW_NO_ROW;
}

static void draw_page(void) {
    struct draw d = pen();
    switch (s.tab) {
    case PAGE_PERFORMANCE: draw_performance(); break;
    case PAGE_MEMORY: draw_memory(); break;
    case PAGE_TEMPERATURES: draw_temperatures(); break;
    default: draw_table(&d, table_rect(), &s.table, s.first[s.tab], chosen_row()); break;
    }
}

static struct canvas_rect second_button(void) {
    struct canvas_rect b = button();
    return (struct canvas_rect){b.x - BUTTON_W - 8, b.y, b.w, b.h};
}

/* One of the foot's buttons, pale while nothing is picked out for it to act on. */
static void foot_button(struct canvas_rect b, const char *label) {
    struct draw d = pen();
    canvas_round_rect(d.canvas, b, 6, look_field(chosen() != 0 ? 230 : 120));
    draw_text(&d, b.x + (b.w - canvas_text_width(&s.font, 14.0f, label)) / 2, b.y + 19, 14.0f, label,
              chosen() != 0 ? look_ink() : look_grey());
}

static void draw_foot(void) {
    struct draw d = pen();
    struct canvas_rect b = button();
    char text[96];
    int32_t y = HEIGHT - 12;
    if (s.tab == PAGE_PROCESSES || s.tab == PAGE_APPLICATIONS) {
        foot_button(b, s.tab == PAGE_PROCESSES ? "End Process" : "End Task");
    }
    if (s.tab == PAGE_APPLICATIONS) {
        foot_button(second_button(), "Switch To");
    }
    draw_text(&d, PAD, HEIGHT - FOOT_H + 27, 13.0f, s.said, look_grey());
    snprintf(text, sizeof text, "Processes: %u", s.now.nprocesses);
    draw_text(&d, PAD + 4, y, 13.0f, text, look_ink());
    snprintf(text, sizeof text, "CPU Usage: %u%%", s.now.cpu_percent);
    draw_text(&d, WIDTH / 3, y, 13.0f, text, look_ink());
    snprintf(text, sizeof text, "Mem Usage: %llu MB / %llu MB", (unsigned long long)(sysarea_used_kb(&s.now) / 1024u),
             (unsigned long long)(s.now.total_kb / 1024u));
    draw_text(&d, WIDTH * 2 / 3, y, 13.0f, text, look_ink());
}

static void keep_the_scroll_in_range(void);

static void draw(void) {
    struct canvas_rect body = {0, UI_CONTENT_TOP, WIDTH, HEIGHT - UI_CONTENT_TOP};
    keep_the_scroll_in_range();
    for (uint32_t i = 0; i < PAGES; i++) {
        view_items[i].checked = i == (uint32_t)s.tab;
    }
    do {
        ui_draw_begin(&s.ui, &s.win);
        canvas_fill(&s.win.canvas, body, UI_PAPER);
        draw_head();
        draw_tabs();
        draw_page();
        draw_foot();
        ui_menu_draw(&s.menu, &s.win.canvas);
    } while (!ui_draw_end(&s.ui, &s.win));
    ui_damage(&s.ui, &s.win, body);
}

/* ── events ────────────────────────────────────────────────────────────── */

static bool inside(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static void show(enum pages_tab tab) {
    s.tab = tab;
    s.said[0] = '\0';
    fill_table();
    draw();
}

/* The pid behind what is picked out: the process itself, or the chosen window's owner; 0: none known. */
static uint32_t pid_to_end(void) {
    for (uint32_t i = 0; s.tab == PAGE_APPLICATIONS && i < s.windows; i++) {
        if (s.window[i].number == s.chosen_window) {
            return s.window[i].pid;
        }
    }
    return s.tab == PAGE_PROCESSES ? s.chosen_pid : 0;
}

/* Asks the chosen process (or the chosen window's owner) to end, and says what came of asking. */
static void end_the_chosen(void) {
    uint32_t pid = pid_to_end();
    if (pid == 0 || pid == (uint32_t)getpid()) {
        snprintf(s.said, sizeof s.said, "%s", pid == 0 ? "Nothing chosen whose owner is known." : "That is this program: File, Exit ends it.");
    } else if (kill((pid_t)pid, SIGTERM) == 0) {
        snprintf(s.said, sizeof s.said, "Asked process %u to end.", pid);
    } else {
        snprintf(s.said, sizeof s.said, "Process %u could not be ended: %s.", pid, strerror(errno));
    }
    s.chosen_pid = s.chosen_window = 0;
    draw();
}

/* The first row a table may begin at so that its last row is still at the foot: 0 when all fit. */
static uint32_t last_first_row(void) {
    uint32_t fits = draw_table_fits(table_rect());
    return s.table.rows > fits ? s.table.rows - fits : 0;
}

/* The shown table's scroll brought back in range: a table that got shorter, or a window that got
 * taller, must not leave rows hidden above with no way down to them. */
static void keep_the_scroll_in_range(void) {
    uint32_t last = last_first_row();
    s.first[s.tab] = s.first[s.tab] > last ? last : s.first[s.tab];
}

static void wheel(uint32_t buttons) {
    uint32_t last = last_first_row();
    uint32_t *first = &s.first[s.tab];
    if ((buttons & WHEEL_UP) != 0) {
        *first = *first > 3u ? *first - 3u : 0;
    } else {
        *first = *first + 3u < last ? *first + 3u : last;
    }
    draw();
}

/* A press on a column's title of the Processes table sorts by it; true when it was one. */
static bool press_a_title(int32_t x, int32_t y) {
    uint32_t column = s.tab == PAGE_PROCESSES ? draw_table_column_at(table_rect(), &s.table, x, y) : DRAW_NO_ROW;
    if (column == DRAW_NO_ROW) {
        return false;
    }
    s.sort = pages_sort_pressed(s.sort, column);
    fill_table();
    draw();
    return true;
}

static void press(int32_t x, int32_t y) {
    uint32_t row = draw_table_row_at(table_rect(), y, s.first[s.tab]);
    if (press_a_title(x, y)) {
        return;
    }
    for (uint32_t i = 0; i < PAGES; i++) {
        if (inside(tab_rect(i), x, y)) {
            show((enum pages_tab)i);
            return;
        }
    }
    if (chosen() != 0 && inside(button(), x, y)) {
        end_the_chosen();
    } else if (s.tab == PAGE_APPLICATIONS && s.chosen_window != 0 && inside(second_button(), x, y)) {
        ui_activate(&s.ui, s.chosen_window);
    } else if (inside(table_rect(), x, y) && row < s.table.rows) {
        s.chosen_sensor = s.tab == PAGE_TEMPERATURES ? s.table.key[row] : s.chosen_sensor;
        s.chosen_pid = s.tab == PAGE_PROCESSES ? s.table.key[row] : 0;
        s.chosen_window = s.tab == PAGE_APPLICATIONS ? s.table.key[row] : 0;
        draw();
    }
}

static void chose(uint32_t id) {
    if (id >= ID_VIEW && id < ID_VIEW + PAGES) {
        show((enum pages_tab)(id - ID_VIEW));
    }
}

/* False when the program is to end (File, Exit). */
static bool on_pointer(const struct window_event *ev) {
    struct ui_menu_result m = ui_menu_pointer(&s.menu, ev->x, ev->y, ev->buttons);
    bool pressed = (ev->buttons & 1u) != 0 && (s.buttons & 1u) == 0;
    s.buttons = ev->buttons;
    if (m.chosen == ID_EXIT) {
        return false;
    }
    if (m.taken || m.changed) {
        chose(m.chosen);
        draw();
        return true;
    }
    if ((ev->buttons & (WHEEL_UP | WHEEL_DOWN)) != 0) {
        wheel(ev->buttons);
    } else if (pressed) {
        press(ev->x, ev->y);
    }
    return true;
}

static void take_size(int32_t width, int32_t height) {
    if (width >= 640 && height >= 480 && ui_window_resize(&s.ui, &s.win, width, height) == 0) {
        draw();
    }
}

static double seconds_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void run(void) {
    struct window_event ev;
    double sampled = seconds_now();
    for (;;) {
        int got = ui_next_event(&s.ui, &ev, 250);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE) || (got == 1 && ev.kind == EV_POINTER && !on_pointer(&ev))) {
            return;
        }
        if (got == 1 && ev.kind == EV_LOOK) {
            draw();
        } else if (got == 1 && ev.kind == EV_CONFIGURE) {
            take_size(ev.x, ev.y);
        }
        if (seconds_now() - sampled >= 1.0 && !ui_menu_is_open(&s.menu)) {
            sampled = seconds_now();
            sample();
            fill_table();
            draw();
        }
    }
}

/* ── the program ───────────────────────────────────────────────────────── */

static bool load_font(const char *path) {
    FILE *file = fopen(path, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    bool ok = n > 0 && n < (4L << 20) && fseek(file, 0, SEEK_SET) == 0 && (s.font_bytes = malloc((size_t)n)) != NULL &&
              fread(s.font_bytes, 1, (size_t)n, file) == (size_t)n && canvas_font_load(&s.font, s.font_bytes, (size_t)n) == 0;
    if (file != NULL) {
        fclose(file);
    }
    return ok;
}

static void map_the_area(void) {
    int fd = open("/dev/system_info", O_RDONLY | O_CLOEXEC);
    void *at = fd >= 0 ? mmap(NULL, SYSINFO_BYTES, PROT_READ, MAP_SHARED, fd, 0) : MAP_FAILED;
    s.area = at != MAP_FAILED ? at : NULL;
    if (fd >= 0) {
        close(fd); /* the mapping keeps the kernel taking pictures */
    }
}

/* The tab named on the command line (the panel's charts name theirs), or Processes. */
static enum pages_tab tab_named(const char *name) {
    for (uint32_t i = 0; name != NULL && i < PAGES; i++) {
        if (strcasecmp(name, pages_name((enum pages_tab)i)) == 0) {
            return (enum pages_tab)i;
        }
    }
    return PAGE_PROCESSES;
}

static void begin(const char *tab) {
    static char text[FILE_MAX];
    uint32_t count = 0;
    for (uint32_t i = 0; i < PAGES; i++) {
        view_items[i] = (struct ui_menu_item){pages_name((enum pages_tab)i), ID_VIEW + i, false};
    }
    ui_menu_init(&s.menu, &s.font, UI_CONTENT_TOP, titles, 2);
    if (!read_text("/proc/cpuinfo", text, sizeof text) || !procfacts_cpu(text, s.cpu_type, sizeof s.cpu_type, &count)) {
        snprintf(s.cpu_type, sizeof s.cpu_type, "unknown");
    }
    map_the_area();
    s.tab = tab_named(tab);
    sample();
    fill_table();
}

int main(int argc, char **argv) {
    static const char font[] = "/usr/share/fonts/inter/Inter-Medium.ttf";
    if (!load_font(font) || !canvas_font_is(&s.font, font)) {
        fprintf(stderr, "rio-tasks: no font\n");
        return 1;
    }
    if (ui_connect(&s.ui) != 0 || ui_window_open(&s.ui, &s.win, START_WIDTH, START_HEIGHT, "Task Manager") != 0) {
        fprintf(stderr, "rio-tasks: %s\n", strerror(errno));
        return 1;
    }
    ui_window_resizable(&s.ui, &s.win);
    begin(argc > 1 ? argv[1] : NULL);
    draw();
    run();
    ui_window_close(&s.ui, &s.win);
    ui_disconnect(&s.ui);
    return 0;
}
