/* The views' facts, read from the running system: minikern's /proc, the
 * mounted volumes, the interfaces. Every read can fail (another kernel, a
 * file gone): a fact that cannot be read says so, and nothing is invented. */
#define _GNU_SOURCE
#include "panes.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/statvfs.h>
#include <sys/sysinfo.h>
#include <sys/utsname.h>
#include <unistd.h>

#ifndef RIO_VERSION
#define RIO_VERSION "0.0"
#endif
#ifndef RIO_BUILD
#define RIO_BUILD 0 /* not a stamped build */
#endif

#define FILE_ROOM 4096u

/* A whole small file as text ("" when it cannot be read). */
static const char *text_of(const char *path) {
    static char text[FILE_ROOM];
    FILE *f = fopen(path, "r");
    size_t n = f != NULL ? fread(text, 1, sizeof text - 1u, f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    text[n] = '\0';
    return text;
}

/* A fact that is one "key: value" line of a /proc file, or "unknown". */
static void fact_from(struct fact *out, uint32_t *n, const char *label, const char *text, const char *key) {
    char value[FACT_VALUE] = "unknown";
    (void)facts_value(text, key, value, sizeof value);
    fact_add(out, n, FACT_NO_SHARE, label, "%s", value);
}

static uint32_t display_facts(struct fact *out) {
    const char *display = text_of("/proc/display");
    char mhz[24] = "", rate[24];
    uint32_t n = 0;
    fact_from(out, &n, "Resolution", display, "mode");
    (void)facts_value(display, "refresh_mhz", mhz, sizeof mhz);
    facts_refresh(mhz, rate, sizeof rate);
    fact_add(out, &n, FACT_NO_SHARE, "Refresh rate", "%s", rate);
    fact_from(out, &n, "Monitor", display, "monitor");
    fact_from(out, &n, "Output", display, "state");
    fact_add(out, &n, FACT_NO_SHARE, "Modes the board has", "1280x720 and 1920x1080, at 60 Hz");
    fact_add(out, &n, FACT_NO_SHARE, "Changing it", "at the next start: minikern.hdmi in /boot/cmdline.txt");
    return n;
}

/* The first interface that is up, not the loopback, with an IPv4 address. */
static const struct ifaddrs *wired(const struct ifaddrs *all) {
    for (const struct ifaddrs *a = all; a != NULL; a = a->ifa_next) {
        if (a->ifa_addr != NULL && a->ifa_addr->sa_family == AF_INET && (a->ifa_flags & IFF_UP) != 0 &&
            (a->ifa_flags & IFF_LOOPBACK) == 0) {
            return a;
        }
    }
    return NULL;
}

static uint32_t network_facts(struct fact *out) {
    struct ifaddrs *all = NULL;
    char ip[INET_ADDRSTRLEN] = "", mask[INET_ADDRSTRLEN] = "";
    uint32_t n = 0;
    const struct ifaddrs *a = getifaddrs(&all) == 0 ? wired(all) : NULL;
    if (a == NULL) {
        fact_add(out, &n, FACT_NO_SHARE, "Connection", "none: no interface is up with an address");
    } else {
        (void)inet_ntop(AF_INET, &((const struct sockaddr_in *)(const void *)a->ifa_addr)->sin_addr, ip, sizeof ip);
        if (a->ifa_netmask != NULL) {
            (void)inet_ntop(AF_INET, &((const struct sockaddr_in *)(const void *)a->ifa_netmask)->sin_addr, mask, sizeof mask);
        }
        fact_add(out, &n, FACT_NO_SHARE, "Connection", "wired, up");
        fact_add(out, &n, FACT_NO_SHARE, "Interface", "%.15s", a->ifa_name);
        fact_add(out, &n, FACT_NO_SHARE, "Address", "%s", ip);
        fact_add(out, &n, FACT_NO_SHARE, "Netmask", "%s", mask[0] != '\0' ? mask : "unknown");
        fact_add(out, &n, FACT_NO_SHARE, "Configured", "by DHCP, at start");
    }
    if (all != NULL) {
        freeifaddrs(all);
    }
    return n;
}

/* One mounted volume: how full it is. */
static void volume_fact(struct fact *out, uint32_t *n, const char *label, const char *mount) {
    struct statvfs v;
    char used[24], total[24];
    uint64_t all, taken;
    if (statvfs(mount, &v) != 0 || v.f_blocks == 0) {
        return;
    }
    all = (uint64_t)v.f_blocks * v.f_frsize, taken = all - (uint64_t)v.f_bfree * v.f_frsize;
    facts_size(taken, used, sizeof used);
    facts_size(all, total, sizeof total);
    fact_add(out, n, facts_share(taken, all), label, "%s of %s used", used, total);
}

/* minikern's /proc/volumes: "device type label uuid bytes mount options",
 * a mounted one's mount a path. */
static uint32_t storage_facts(struct fact *out) {
    const char *volumes = text_of("/proc/volumes");
    uint32_t n = 0;
    for (const char *line = volumes; line != NULL && *line != '\0'; line = strchr(line, '\n'), line += line != NULL) {
        char device[32], type[16], label[32], uuid[48], mount[64], name[FACT_LABEL];
        unsigned long long bytes = 0;
        if (sscanf(line, "%31s %15s %31s %47s %llu %63s", device, type, label, uuid, &bytes, mount) == 6 && mount[0] == '/') {
            snprintf(name, sizeof name, "%.12s (%.20s)", label, mount);
            volume_fact(out, &n, name, mount);
        }
    }
    if (n == 0) {
        volume_fact(out, &n, "This disk (/)", "/"); /* another kernel: at least the root */
    }
    return n;
}

static uint32_t sound_facts(struct fact *out) {
    const char *areas = text_of("/proc/areas");
    const char *line = strstr(areas, "core.servers.audio.playback ");
    bool serving = line != NULL && strstr(line, " 0 mapped") == NULL && strstr(line, " mapped") != NULL;
    uint32_t n = 0;
    fact_add(out, &n, FACT_NO_SHARE, "Sound server", "%s", serving ? "running" : "not running");
    fact_add(out, &n, FACT_NO_SHARE, "Output", "%s", access("/dev/pcm0", F_OK) == 0 ? "HDMI (/dev/pcm0)" : "no device");
    fact_add(out, &n, FACT_NO_SHARE, "Format", "48 kHz, mixed in 32-bit float");
    return n;
}

static uint32_t about_facts(struct fact *out) {
    struct utsname u = {0};
    struct sysinfo si = {0};
    char built[32], memory[24], host[64] = "unknown";
    uint32_t n = 0, cpus = facts_processors(text_of("/proc/cpuinfo"));
    (void)uname(&u);
    (void)sysinfo(&si);
    (void)gethostname(host, sizeof host - 1u);
    facts_build_time(RIO_BUILD, built, sizeof built);
    facts_size((uint64_t)si.totalram * (si.mem_unit != 0 ? si.mem_unit : 1u), memory, sizeof memory);
    fact_add(out, &n, FACT_NO_SHARE, "System", "RIO OS");
    fact_add(out, &n, FACT_NO_SHARE, "Version", "%s.%llu", RIO_VERSION, (unsigned long long)RIO_BUILD);
    fact_add(out, &n, FACT_NO_SHARE, "Built", "%s", built);
    fact_add(out, &n, FACT_NO_SHARE, "Kernel", "%.24s %.24s", u.sysname, u.release);
    fact_add(out, &n, FACT_NO_SHARE, "Computer name", "%.60s", host);
    fact_add(out, &n, FACT_NO_SHARE, "Processor", "%u x RISC-V 64-bit (%.16s)", cpus, u.machine);
    fact_add(out, &n, FACT_NO_SHARE, "Memory", "%s", memory);
    fact_add(out, &n, FACT_NO_SHARE, "Running for", "%ld h %ld min", si.uptime / 3600, si.uptime / 60 % 60);
    return n;
}

static uint32_t update_facts(struct fact *out) {
    uint32_t n = 0;
    fact_add(out, &n, FACT_NO_SHARE, "Installed", "RIO OS %s.%llu", RIO_VERSION, (unsigned long long)RIO_BUILD);
    fact_add(out, &n, FACT_NO_SHARE, "Update source", "none configured");
    fact_add(out, &n, FACT_NO_SHARE, "Status", "RIO has no update server yet: nothing is checked");
    fact_add(out, &n, FACT_NO_SHARE, "How it is updated", "new builds are installed from the development machine");
    return n;
}

static const struct pane all_panes[] = {
    {.name = "Desktop", .icon = ICON_PREFERENCES, .about = "How the desktop looks and tells the time.", .controls = true},
    {.name = "Display", .icon = ICON_MONITOR, .about = "The screen this computer shows on.", .facts = display_facts},
    {.name = "Network", .icon = ICON_BROWSER, .about = "How this computer is connected.", .facts = network_facts},
    {.name = "Storage", .icon = ICON_DRIVE, .about = "The disks in use and how full they are.", .facts = storage_facts},
    {.name = "Sound", .icon = ICON_MEDIA, .about = "Where sound goes.", .facts = sound_facts},
    {.name = "This RIO OS", .icon = ICON_HOME, .about = "What this system is.", .facts = about_facts},
    {.name = "Software Update", .icon = ICON_CALENDAR, .about = "The installed version and where new ones come from.", .facts = update_facts},
};

const struct pane *panes(uint32_t *count) {
    *count = sizeof all_panes / sizeof all_panes[0];
    return all_panes;
}
