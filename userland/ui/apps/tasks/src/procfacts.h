/* procfacts — what the task manager reads as text because the
 * system-information area does not carry it (plan E4.20): each network
 * interface's counters, the sockets, the temperature sensors, a few
 * lines of memory, the volumes and the processor's name. The parsers are
 * pure and host-tested: a /proc file is text somebody else wrote, so a line
 * that is not in the expected shape is skipped, never guessed at. */
#ifndef RIO_TASKS_PROCFACTS_H
#define RIO_TASKS_PROCFACTS_H

#include <stdbool.h>
#include <stdint.h>

struct procfacts_interface {
    char name[16];
    uint64_t rx_bytes, rx_packets, rx_errors, rx_dropped;
    uint64_t tx_bytes, tx_packets;
};

/* The interfaces of /proc/net/dev, at most `room` of them; how many. */
uint32_t procfacts_interfaces(const char *netdev, struct procfacts_interface *out, uint32_t room);

struct procfacts_socket {
    char local[24], remote[24]; /* a.b.c.d:port */
    const char *state;          /* LISTEN, ESTABLISHED, ..., or "" for a state this does not name */
    uint32_t uid;
};

/* The IPv4 sockets of /proc/net/tcp or /proc/net/udp (`tcp`: which), at most
 * `room` of them; how many. */
uint32_t procfacts_sockets(const char *table, bool tcp, struct procfacts_socket *out, uint32_t room);

/* The kilobytes of one line of /proc/meminfo ("Areas", "SwapTotal"). False
 * when there is no such line. */
bool procfacts_meminfo(const char *meminfo, const char *key, uint64_t *kb);

struct procfacts_volume {
    char device[24], type[12], label[24], at[48];
    uint64_t bytes;
};

/* The volumes of /proc/volumes, at most `room` of them; how many. One that is
 * not mounted has `at` empty. */
uint32_t procfacts_volumes(const char *text, struct procfacts_volume *out, uint32_t room);

struct procfacts_sensor {
    char name[12]; /* "soc", "nvme0", "nvme0.1" */
    char what[64]; /* what it is, in words */
    int32_t now, lowest, highest; /* millidegrees */
};

/* The temperature sensors of minikern's /proc/sensors ("<name> <now>
 * <lowest> <highest> <what it is>" a line), at most `room` of them; how many. */
uint32_t procfacts_sensors(const char *text, struct procfacts_sensor *out, uint32_t room);

struct procfacts_window {
    uint32_t number, pid; /* the display server's number for it; its owner, 0 when not known */
    char title[40];
};

/* The open windows of the display server's list ("<number> <pid> <title>" a
 * line), at most `room` of them; how many. */
uint32_t procfacts_windows(const char *text, struct procfacts_window *out, uint32_t room);

/* The processor's name from /proc/cpuinfo (its `uarch`, or its `isa` when
 * there is none) and how many there are. False when no processor is listed. */
bool procfacts_cpu(const char *cpuinfo, char *name, uint32_t room, uint32_t *count);

#endif
