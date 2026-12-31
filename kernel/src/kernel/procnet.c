/* procnet — /proc/net: the interface counters, the ARP cache and the TCP and
 * UDP tables, in Linux's formats.
 *
 * **Linux's formats, field for field**, because they are what network tools
 * read: net-tools' ifconfig and netstat, busybox, and QuokkaOS's own. An
 * address is the hex of the 32-bit word as it lies in memory on a
 * little-endian machine (127.0.0.1 is `0100007F`), a port is plain hex, and
 * a TCP state is Linux's number for it — not this stack's enum, whose order
 * differs.
 *
 * Every generator runs under the kernel lock, which is what the stack's
 * tables belong to, so a line is never half of one connection and half of
 * the next. */
#include "kernel/procnet.h"

#include <stdbool.h>
#include <stdint.h>

#include "core/errno.h"
#include "core/net/tcp.h"
#include "kernel/net.h"
#include "kernel/procfs.h"
#include "kernel/proctext.h"
#include "kernel/socket.h"
#include "lib/kfmt.h"
#include "core/console.h"

/* Linux's TCP state numbers (`include/net/tcp_states.h`), by this stack's
 * `enum tcp_state`. */
static const uint8_t linux_tcp_state[] = {
    [TCP_CLOSED] = 0x07,     [TCP_LISTEN] = 0x0a,     [TCP_SYN_SENT] = 0x02,
    [TCP_SYN_RECEIVED] = 0x03, [TCP_ESTABLISHED] = 0x01, [TCP_FIN_WAIT_1] = 0x04,
    [TCP_FIN_WAIT_2] = 0x05, [TCP_CLOSE_WAIT] = 0x08, [TCP_CLOSING] = 0x0b,
    [TCP_LAST_ACK] = 0x09,   [TCP_TIME_WAIT] = 0x06,
};

#define UDP_STATE_ESTABLISHED 0x01u
#define UDP_STATE_CLOSE 0x07u
#define ARP_HW_ETHER 0x1u
#define ARP_FLAG_COMPLETE 0x2u /* ATF_COM: the hardware address is known */

/* An IPv4 address as /proc/net prints it: the bytes in memory order. */
static uint32_t proc_ip4(ip4_t ip) {
    return ((ip & 0xffu) << 24) | ((ip & 0xff00u) << 8) | ((ip >> 8) & 0xff00u) | (ip >> 24);
}

/* An IPv6 address as /proc/net prints it: four words, each in memory order. */
static void put_ip6(struct text *t, const uint8_t a[16]) {
    for (uint32_t w = 0; w < 4u; w++) {
        const uint8_t *b = a + 4u * w;
        put(t, "%02X%02X%02X%02X", b[3], b[2], b[1], b[0]);
    }
}

/* ── /proc/net/dev ─────────────────────────────────────────────────────── */

/* One interface's counters, as a /proc/net/dev line carries them. */
struct dev_line {
    const char *name;
    uint64_t rx_bytes;
    uint32_t rx_packets, rx_errs, rx_drop;
    uint64_t tx_bytes;
    uint32_t tx_packets;
};

/* One interface's line: receive, then transmit, each in Linux's columns. */
static void put_dev_line(struct text *t, const struct dev_line *d) {
    put(t, "%6s: %8llu %7u %4u %4u    0     0          0         0 ", d->name,
        (unsigned long long)d->rx_bytes, d->rx_packets, d->rx_errs, d->rx_drop);
    put(t, "%8llu %7u    0    0    0     0       0          0\n", (unsigned long long)d->tx_bytes,
        d->tx_packets);
}

/* Errors are frames that could not be read (malformed, bad checksum, a
 * fragment this stack does not reassemble); drops are packets read and
 * then refused (no port, rate limit, a full loopback queue). Frames for
 * another host are neither, as on Linux. */
static void put_link_line(struct text *t, const struct netif *nif) {
    const struct net_stats *st = &nif->stats;
    uint32_t errs = st->drop_malformed + st->drop_checksum + st->drop_fragment;
    uint32_t drop = st->drop_no_port + st->drop_rate_limited + st->drop_loop_full;
    put_dev_line(t, &(struct dev_line){nif->name, st->rx_bytes, st->rx_frames, errs, drop, st->tx_bytes,
                                       st->tx_frames});
}

static uint32_t dev_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    const struct net_stats *st = &knet_interface()->stats;
    put(&t, "Inter-|   Receive                                                |  Transmit\n");
    put(&t, " face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs "
            "drop fifo colls carrier compressed\n");
    put_dev_line(&t, &(struct dev_line){"lo", st->lo_bytes, st->lo_packets, 0, 0, st->lo_bytes, st->lo_packets});
    for (const struct netif *nif = knet_interface(); nif != NULL; nif = nif->link_next) {
        put_link_line(&t, nif);
    }
    return t.at;
}

/* ── /proc/net/arp ─────────────────────────────────────────────────────── */

/* A hardware address as aa:bb:cc:dd:ee:ff. */
static void mac_text(const uint8_t mac[ETH_ALEN], char out[18]) {
    (void)kfmt_snprintf(out, 18, "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4],
                        mac[5]);
}

/* Every entry known or asked for: an asked-for one is incomplete, with the
 * zero address, as Linux lists it. */
static void put_arp_of(struct text *t, const struct netif *nif) {
    for (uint32_t i = 0; i < NET_ARP_ENTRIES; i++) {
        const struct arp_entry *e = &nif->arp[i];
        char ip[16], hw[18];
        if (!e->valid && !e->requested) {
            continue;
        }
        (void)ip4_format(e->ip, ip);
        mac_text(e->valid ? e->mac : (const uint8_t[ETH_ALEN]){0}, hw);
        put(t, "%-16s 0x%-9x 0x%-9x %-21s *        %s\n", ip, ARP_HW_ETHER, e->valid ? ARP_FLAG_COMPLETE : 0u, hw,
            nif->name);
    }
}

static uint32_t arp_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    put(&t, "IP address       HW type     Flags       HW address            Mask     Device\n");
    for (const struct netif *nif = knet_interface(); nif != NULL; nif = nif->link_next) {
        put_arp_of(&t, nif);
    }
    return t.at;
}

/* ── /proc/net/tcp and tcp6 ────────────────────────────────────────────── */

/* Whether a connection is listed in tcp6: one over IPv6, or a listener that
 * hears IPv6 (a dual-stack wildcard listener is shown there alone, as on
 * Linux). */
static bool tcp_is_v6(const struct tcp_conn *c) {
    return c->v6 || (c->state == TCP_LISTEN && (c->families & TCP_FAMILY_V6) != 0);
}

static void put_tcp_tail(struct text *t, const struct tcp_conn *c) {
    put(t, " %02X %08X:%08X 00:00000000 00000000     0        0 %u 1 0000000000000000\n",
        linux_tcp_state[c->state], c->tx_len, c->state == TCP_LISTEN ? 0u : c->rx_len, sock_tcp_ino(c));
}

static uint32_t tcp_table(char *out, uint32_t room, bool v6) {
    struct text t = {out, room, 0};
    const struct tcp_stack *stack = knet_tcp();
    uint32_t sl = 0;
    put(&t, "  sl  local_address%s rem_address%s   st tx_queue rx_queue tr tm->when retrnsmt   uid  "
            "timeout inode\n", v6 ? "                         " : "", v6 ? "                         " : "");
    for (uint32_t i = 0; i < TCP_MAX_CONNS; i++) {
        const struct tcp_conn *c = &stack->conns[i];
        if (c->state == TCP_CLOSED || tcp_is_v6(c) != v6) {
            continue;
        }
        put(&t, "%4u: ", sl++);
        if (v6) {
            put_ip6(&t, c->local_ip6);
            put(&t, ":%04X ", c->local_port);
            put_ip6(&t, c->remote_ip6);
            put(&t, ":%04X", c->remote_port);
        } else {
            put(&t, "%08X:%04X %08X:%04X", proc_ip4(c->local_ip), c->local_port, proc_ip4(c->remote_ip),
                c->remote_port);
        }
        put_tcp_tail(&t, c);
    }
    return t.at;
}

static uint32_t tcp_file(char *out, uint32_t room) {
    return tcp_table(out, room, false);
}

static uint32_t tcp6_file(char *out, uint32_t room) {
    return tcp_table(out, room, true);
}

/* ── /proc/net/udp and udp6 ────────────────────────────────────────────── */

/* One bound port. A port the kernel holds for itself has no socket and is
 * shown on the wildcard address, unconnected. */
static void put_udp_line(struct text *t, uint32_t sl, uint16_t port, const struct sock_view *v, bool v6) {
    put(t, "%5u: ", sl);
    if (v6) {
        put_ip6(t, v->local.ip6);
        put(t, ":%04X ", port);
        put_ip6(t, v->remote.ip6);
    } else {
        put(t, "%08X:%04X %08X", proc_ip4(v->local.ip), port, proc_ip4(v->remote.ip));
    }
    put(t, ":%04X %02X %08X:%08X 00:00000000 00000000     0        0 %u 2 0000000000000000 0\n",
        v->connected ? v->remote.port : 0u, v->connected ? UDP_STATE_ESTABLISHED : UDP_STATE_CLOSE, 0u,
        v->rx_bytes, v->ino);
}

static uint32_t udp_table(char *out, uint32_t room, bool v6) {
    struct text t = {out, room, 0};
    const struct netif *nif = knet_interface();
    uint32_t sl = 0;
    put(&t, "   sl  local_address%s rem_address%s   st tx_queue rx_queue tr tm->when retrnsmt   uid  "
            "timeout inode ref pointer drops\n", v6 ? "                         " : "",
        v6 ? "                         " : "");
    for (uint32_t i = 0; i < NET_UDP_PORTS; i++) {
        struct sock_view v = {0};
        if (nif->udp[i].receive == NULL) {
            continue;
        }
        if (!sock_udp_view(&nif->udp[i], &v)) {
            v = (struct sock_view){0};
        }
        if (v.v6family == v6) {
            put_udp_line(&t, sl++, nif->udp_port[i], &v, v6);
        }
    }
    return t.at;
}

static uint32_t udp_file(char *out, uint32_t room) {
    return udp_table(out, room, false);
}

static uint32_t udp6_file(char *out, uint32_t room) {
    return udp_table(out, room, true);
}

/* ── /proc/net/stack ───────────────────────────────────────────────────── */

/* One counter, `name value`. */
static void put_counter(struct text *t, const char *name, uint64_t value) {
    put(t, "%s %llu\n", name, (unsigned long long)value);
}

/* A remembered segment: ports, flags (hex), the sender's state (this
 * stack's enum), sequence, acknowledgement and length or queued bytes. */
static void put_seen(struct text *t, const char *name, const struct tcp_seen *w) {
    put(t, "%s %u>%u flags %02x state %u seq %u ack %u len %u\n", name, w->sport, w->dport, w->flags, w->state,
        w->seq, w->ack, w->len);
}

/* The stack's own counters, one `name value` per line, which Linux has no
 * file for. Before this they were printed only at shutdown
 * (`knet_report_counters`), so a long stress run could not watch resets,
 * no-socket segments or a full loopback queue grow while it ran
 * (2026-12-16, test/hil/stress.py samples it every minute). */
static uint32_t stack_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    const struct net_stats *n = &knet_interface()->stats;
    const struct tcp_stats *c = &knet_tcp()->stats;
    put_counter(&t, "lo_packets", n->lo_packets);
    put_counter(&t, "drop_loop_full", n->drop_loop_full);
    put_counter(&t, "drop_no_port", n->drop_no_port);
    put_counter(&t, "tcp_segments_in", c->segments_in);
    put_counter(&t, "tcp_segments_out", c->segments_out);
    put_counter(&t, "tcp_connections", c->connections);
    put_counter(&t, "tcp_retransmits", c->retransmits);
    put_counter(&t, "tcp_fast_retransmits", c->fast_retransmits);
    put_counter(&t, "tcp_resets_sent", c->resets_sent);
    put_counter(&t, "tcp_drop_no_socket", c->drop_no_socket);
    put_counter(&t, "tcp_drop_out_of_window", c->drop_out_of_window);
    put_counter(&t, "tcp_drop_out_of_order", c->drop_out_of_order);
    put_counter(&t, "tcp_drop_backlog_full", c->drop_backlog_full);
    put_counter(&t, "tcp_drop_bad_reset", c->drop_bad_reset);
    put_counter(&t, "tcp_acks_unsent", c->acks_unsent);
    put_counter(&t, "tcp_time_wait_recycled", c->time_wait_recycled);
    put_counter(&t, "tcp_table_full", c->table_full);
    put_counter(&t, "tcp_most_in_use", c->most_in_use);
    put_counter(&t, "tcp_fin_wait_2_expired", c->fin_wait_2_expired);
    put_seen(&t, "tcp_last_no_socket", &c->last_no_socket);
    put_seen(&t, "tcp_last_retransmit", &c->last_retransmit);
    return t.at;
}

/* The files, in the order they are registered. */
static const struct {
    const char *path;
    procfs_fn fn;
} net_files[] = {
    {"/proc/net/dev", dev_file}, {"/proc/net/arp", arp_file}, {"/proc/net/tcp", tcp_file},
    {"/proc/net/tcp6", tcp6_file}, {"/proc/net/udp", udp_file}, {"/proc/net/udp6", udp6_file},
    {"/proc/net/stack", stack_file},
};

/* Registers every file, saying which did not fit: a registration ignored is
 * a file that silently does not exist (CLAUDE.md §5). */
void procnet_install(void) {
    for (uint32_t i = 0; i < sizeof net_files / sizeof net_files[0]; i++) {
        if (procfs_add(net_files[i].path, net_files[i].fn) != KERR_OK) {
            kprintf("procnet: %s not registered (the /proc table is full)\n", net_files[i].path);
        }
    }
}
