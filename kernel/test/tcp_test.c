/* TCP against a peer and against hostile segments. Two stacks are wired to
 * each other through a programmable wire (which can lose, duplicate and
 * reorder), so handshakes, data transfer, retransmission and close run for
 * real rather than against a script. */
#include "core/net/tcp.h"

#include <stdlib.h>

#include "core/errno.h"
#include "core/net/tcp_internal.h"
#include "ktest.h"
#include "net_frames.h"

#define A_IP IP4(10, 0, 0, 1)
#define B_IP IP4(10, 0, 0, 2)
#define WIRE_MAX 512

static const uint8_t a_mac[6] = {2, 0, 0, 0, 0, 0xa};
static const uint8_t b_mac[6] = {2, 0, 0, 0, 0, 0xb};

/* One side of the wire. */
struct host {
    struct netif nif;
    struct tcp_stack tcp;
    const uint8_t *mac;
};

/* A frame in flight between the two hosts. */
struct inflight {
    uint8_t frame[ETH_FRAME_MAX];
    uint32_t len;
    struct host *to;
};

/* The wire: it carries frames and can be told to misbehave. */
static struct {
    struct inflight q[WIRE_MAX];
    uint32_t n;
    uint32_t drop_every;   /* lose every n-th frame */
    /* Loses exactly one frame, the n-th data-carrying one. A single early
     * loss is what leaves a receiver holding a run above a gap, which is the
     * only state SACK has anything to say about — `drop_every` keeps losing
     * and the hole never stays still long enough to be reported. */
    uint32_t drop_once_at;
    uint32_t dup_every;    /* deliver every n-th frame twice */
    bool reorder;          /* deliver each pair back to front */
    uint32_t carried;
    uint32_t dropped;
    /* A middlebox that clamps: the MSS in every SYN on its way to A is made
     * this (0: left alone), as a tunnel's end does; and the most TCP payload
     * any frame from A carried. */
    uint16_t syn_mss_to_a;
    uint32_t largest_from_a;
} wire;

static struct host host_a, host_b;
static uint64_t clock_ms;

/* Queues a frame for the other host. */
/* The frame's TCP header, or NULL for one that is not IPv4 TCP. */
static uint8_t *tcp_header_of(uint8_t *frame, uint32_t len, uint32_t *payload) {
    uint32_t ihl = (frame[14] & 0x0fu) * 4u, total = (uint32_t)frame[16] << 8 | frame[17];
    uint8_t *tcp = frame + 14u + ihl;
    if (len < 54u || frame[12] != 0x08 || frame[13] != 0x00 || frame[23] != 6u) {
        return NULL;
    }
    *payload = total - ihl - (uint32_t)(tcp[12] >> 4) * 4u;
    return tcp;
}

/* Rewrites a SYN's MSS option (the first option, as both stacks here write
 * it) and puts the checksum right for the change (RFC 1624). */
static void clamp_the_syn(uint8_t *tcp, uint16_t mss) {
    uint32_t sum;
    uint16_t was = (uint16_t)(tcp[22] << 8 | tcp[23]), check = (uint16_t)(tcp[16] << 8 | tcp[17]);
    if ((tcp[13] & 0x02u) == 0 || tcp[20] != 2u || tcp[21] != 4u) {
        return;
    }
    sum = (uint32_t)(uint16_t)~check + (uint16_t)~was + mss;
    sum = (sum & 0xffffu) + (sum >> 16);
    sum = (sum & 0xffffu) + (sum >> 16);
    tcp[22] = (uint8_t)(mss >> 8), tcp[23] = (uint8_t)mss;
    tcp[16] = (uint8_t)(~sum >> 8), tcp[17] = (uint8_t)~sum;
}

/* What the middlebox sees of a frame just queued. */
static void watch_the_wire(const struct host *from, uint8_t *frame, uint32_t len) {
    uint32_t payload = 0;
    uint8_t *tcp = tcp_header_of(frame, len, &payload);
    if (tcp == NULL) {
        return;
    }
    if (from == &host_a) {
        wire.largest_from_a = payload > wire.largest_from_a ? payload : wire.largest_from_a;
    } else if (wire.syn_mss_to_a != 0) {
        clamp_the_syn(tcp, wire.syn_mss_to_a);
    }
}

static int wire_send(void *self, const uint8_t *frame, uint32_t len) {
    struct host *from = self;
    struct host *to = from == &host_a ? &host_b : &host_a;
    wire.carried++;
    if (wire.drop_every != 0 && wire.carried % wire.drop_every == 0) {
        wire.dropped++;
        return KERR_OK;
    }
    if (wire.drop_once_at != 0 && len > 60u) {
        /* Longer than a bare header, so the one lost frame carries data
         * rather than being the handshake's own acknowledgement. */
        wire.drop_once_at--;
        if (wire.drop_once_at == 0) {
            wire.dropped++;
            return KERR_OK;
        }
    }
    if (wire.n >= WIRE_MAX) {
        return KERR_AGAIN;
    }
    memcpy(wire.q[wire.n].frame, frame, len);
    wire.q[wire.n].len = len;
    wire.q[wire.n].to = to;
    watch_the_wire(from, wire.q[wire.n].frame, len);
    wire.n++;
    if (wire.dup_every != 0 && wire.carried % wire.dup_every == 0 && wire.n < WIRE_MAX) {
        wire.q[wire.n] = wire.q[wire.n - 1];
        wire.n++;
    }
    return KERR_OK;
}

/* Delivers everything queued, in the wire's chosen order. Static, because
 * a queue of full frames is far too large for the stack. */
static struct inflight batch[WIRE_MAX];

static void wire_pump(void) {
    for (uint32_t round = 0; round < 64 && wire.n > 0; round++) {
        uint32_t n = wire.n;
        memcpy(batch, wire.q, n * sizeof batch[0]);
        wire.n = 0;
        for (uint32_t i = 0; i < n; i++) {
            uint32_t k = wire.reorder ? (i ^ 1u) : i;
            k = k < n ? k : i;
            net_input(&batch[k].to->nif, batch[k].frame, batch[k].len);
        }
    }
}

/* Advances time on both stacks and moves the wire along. */
static void run_ms(uint64_t ms) {
    for (uint64_t t = 0; t < ms; t += 10) {
        clock_ms += 10;
        wire_pump();
        tcp_tick(&host_a.tcp, clock_ms);
        tcp_tick(&host_b.tcp, clock_ms);
        wire_pump();
    }
}

static void host_init(struct host *h, ip4_t ip, const uint8_t *mac, const uint8_t *peer_mac, ip4_t peer_ip) {
    struct netdev_port dev = {.send = wire_send, .self = h};
    struct net_events ev = {0};
    net_init(&h->nif, mac, &dev, &ev);
    h->nif.ip = ip;
    h->nif.mask = IP4(255, 255, 255, 0);
    h->mac = mac;
    /* Prime the ARP cache, so the test exercises TCP and not ARP. */
    h->nif.arp[0].ip = peer_ip;
    memcpy(h->nif.arp[0].mac, peer_mac, 6);
    h->nif.arp[0].valid = true;
    KTEST_CHECK(tcp_init(&h->tcp, &h->nif, ip * 7919u) == KERR_OK);
}

static void fresh(void) {
    memset(&wire, 0, sizeof wire);
    memset(&host_a, 0, sizeof host_a);
    memset(&host_b, 0, sizeof host_b);
    clock_ms = 1000;
    host_init(&host_a, A_IP, a_mac, b_mac, B_IP);
    host_init(&host_b, B_IP, b_mac, a_mac, A_IP);
}

/* A listener on B, and a connection from A to it. */
static void connect_pair(struct tcp_conn **client, struct tcp_conn **server, struct tcp_conn **listener) {
    struct tcp_conn *l = tcp_alloc(&host_b.tcp);
    struct tcp_conn *c = tcp_alloc(&host_a.tcp);
    KTEST_CHECK(l != NULL && c != NULL);
    KTEST_CHECK(tcp_bind(l, 0, 80) == KERR_OK);
    KTEST_CHECK(tcp_listen(l, 4) == KERR_OK);
    KTEST_CHECK(tcp_connect(c, B_IP, 80) == KERR_OK);
    run_ms(200);
    *server = tcp_accept(l);
    *client = c;
    *listener = l;
}

static void test_handshake(void) {
    struct tcp_conn *c, *s, *l;
    fresh();
    connect_pair(&c, &s, &l);
    KTEST_CHECK(c->state == TCP_ESTABLISHED);
    KTEST_CHECK(s != NULL && s->state == TCP_ESTABLISHED);
    KTEST_CHECK(s->remote_ip == A_IP && s->remote_port == c->local_port);
    KTEST_CHECK(c->remote_port == 80 && c->local_port >= NET_EPHEMERAL_LO);
    KTEST_CHECK(tcp_connect_done(c));
}

static void test_refused_when_nobody_listens(void) {
    struct tcp_conn *c;
    fresh();
    c = tcp_alloc(&host_a.tcp);
    KTEST_CHECK(tcp_connect(c, B_IP, 9999) == KERR_OK);
    run_ms(200);
    KTEST_CHECK(c->state == TCP_CLOSED && c->error == TCP_ECONNREFUSED);
    KTEST_CHECK(host_b.tcp.stats.resets_sent >= 1);
}

static void test_connect_times_out_when_silent(void) {
    struct tcp_conn *c;
    fresh();
    wire.drop_every = 1;  /* nothing gets through */
    c = tcp_alloc(&host_a.tcp);
    KTEST_CHECK(tcp_connect(c, B_IP, 80) == KERR_OK);
    run_ms(60000);
    KTEST_CHECK(c->state == TCP_CLOSED && c->error == TCP_ETIMEDOUT);
    KTEST_CHECK(host_a.tcp.stats.retransmits >= TCP_RETRIES);
}

/* **No segment larger than the peer said it takes.** A server behind a
 * tunnel says less than 1460 in its SYN (Wikimedia's: 1,436) and drops what
 * is larger; this stack read the option and sent 1460 all the same, so every
 * TLS handshake with such a server timed out. Here a middlebox clamps the
 * SYN on its way to A: A's segments stay inside it, and the bytes arrive. */
static void test_segments_no_larger_than_the_peer_takes(void) {
    struct tcp_conn *c, *s, *l;
    static uint8_t out[9000], in[9000];
    uint32_t received = 0;
    fresh();
    wire.syn_mss_to_a = 1400;
    connect_pair(&c, &s, &l);
    KTEST_CHECK(c->state == TCP_ESTABLISHED && c->peer_mss == 1400u && s->peer_mss == TCP_MSS);
    for (uint32_t i = 0; i < sizeof out; i++) {
        out[i] = (uint8_t)(i * 31u + 5u);
    }
    for (uint32_t round = 0, sent = 0; round < 80 && received < sizeof out; round++) {
        int32_t put = tcp_send(c, out + sent, sizeof out - sent), got;
        sent += put > 0 ? (uint32_t)put : 0u;
        run_ms(50);
        got = tcp_recv(s, in + received, sizeof in - received, false);
        received += got > 0 ? (uint32_t)got : 0u;
    }
    KTEST_CHECK(received == sizeof out && memcmp(in, out, sizeof out) == 0);
    KTEST_CHECK(wire.largest_from_a == 1400u);
}

/* A peer that names no MSS is sent the default every host must take, and
 * one that names a hostile few bytes is not obeyed below a floor. */
static void test_what_a_peer_says_of_its_segments_is_bounded(void) {
    struct tcp_conn *c, *s, *l;
    KTEST_CHECK(tcp_peer_mss(0) == 536u && tcp_peer_mss(1) == 64u && tcp_peer_mss(1436) == 1436u);
    fresh();
    wire.syn_mss_to_a = 1;
    connect_pair(&c, &s, &l);
    KTEST_CHECK(c->state == TCP_ESTABLISHED && c->peer_mss == 64u);
    KTEST_CHECK(tcp_send(c, "0123456789012345678901234567890123456789012345678901234567890123456789", 70) == 70);
    run_ms(300);
    KTEST_CHECK(wire.largest_from_a == 64u);
    fresh();
    wire.syn_mss_to_a = 9000; /* more than this stack sends: its own limit stands */
    connect_pair(&c, &s, &l);
    KTEST_CHECK(tcp_mss(c) == TCP_MSS);
}

/* Data both ways, and the bytes arrive in order and whole. */
static void test_data_both_ways(void) {
    struct tcp_conn *c, *s, *l;
    uint8_t out[3000], in[3000];
    int32_t got;
    fresh();
    connect_pair(&c, &s, &l);
    for (uint32_t i = 0; i < sizeof out; i++) {
        out[i] = (uint8_t)(i * 131u + 7u);
    }
    KTEST_CHECK(tcp_send(c, out, sizeof out) == (int32_t)sizeof out);
    run_ms(500);
    got = tcp_recv(s, in, sizeof in, false);
    KTEST_CHECK(got == (int32_t)sizeof out && memcmp(in, out, sizeof out) == 0);
    KTEST_CHECK(tcp_send(s, "pong", 4) == 4);
    run_ms(200);
    KTEST_CHECK(tcp_recv(c, in, sizeof in, false) == 4 && memcmp(in, "pong", 4) == 0);
}

/* A transfer larger than the buffers, fed in as the queue drains. */
static void test_stream_larger_than_the_buffer(void) {
    struct tcp_conn *c, *s, *l;
    static uint8_t out[40000], in[40000];
    uint32_t sent = 0, received = 0;
    fresh();
    connect_pair(&c, &s, &l);
    for (uint32_t i = 0; i < sizeof out; i++) {
        out[i] = (uint8_t)(i * 29u + 3u);
    }
    for (uint32_t round = 0; round < 400 && received < sizeof out; round++) {
        if (sent < sizeof out) {
            int32_t n = tcp_send(c, out + sent, sizeof out - sent);
            sent += n > 0 ? (uint32_t)n : 0u;
        }
        run_ms(50);
        for (int32_t n = tcp_recv(s, in + received, sizeof in - received, false); n > 0;
             n = tcp_recv(s, in + received, sizeof in - received, false)) {
            received += (uint32_t)n;
        }
    }
    KTEST_CHECK(received == sizeof out && memcmp(in, out, sizeof out) == 0);
}

/* The same, over a wire that loses every seventh frame. */
static void test_stream_survives_loss(void) {
    struct tcp_conn *c, *s, *l;
    static uint8_t out[20000], in[20000];
    uint32_t sent = 0, received = 0;
    fresh();
    connect_pair(&c, &s, &l);
    wire.drop_every = 7;
    for (uint32_t i = 0; i < sizeof out; i++) {
        out[i] = (uint8_t)(i ^ 0x5au);
    }
    for (uint32_t round = 0; round < 2000 && received < sizeof out; round++) {
        if (sent < sizeof out) {
            int32_t n = tcp_send(c, out + sent, sizeof out - sent);
            sent += n > 0 ? (uint32_t)n : 0u;
        }
        run_ms(50);
        for (int32_t n = tcp_recv(s, in + received, sizeof in - received, false); n > 0;
             n = tcp_recv(s, in + received, sizeof in - received, false)) {
            received += (uint32_t)n;
        }
    }
    KTEST_CHECK(received == sizeof out && memcmp(in, out, sizeof out) == 0);
    KTEST_CHECK(host_a.tcp.stats.retransmits > 0 && wire.dropped > 0);
}

/* ── selective acknowledgement ─────────────────────────────────────────── */

/* Both ends must come out of the handshake agreeing that SACK is available.
 * This is the gate on everything else: blocks are only ever sent to a peer
 * that offered the option, so if this is false the rest is silently inert
 * and every other SACK test would pass by doing nothing. */
static void test_sack_is_negotiated_both_ways(void) {
    struct tcp_conn *c, *s, *l;
    fresh();
    connect_pair(&c, &s, &l);
    KTEST_CHECK(c->sack_ok);
    KTEST_CHECK(s != NULL && s->sack_ok);
}

/* A receiver holding data above a gap must report it as blocks.
 *
 * Driven by dropping one segment and then sending more: the receiver holds
 * what follows the hole, and its acknowledgements must carry blocks
 * describing it. The assertion is on the sender's recorded blocks rather
 * than on bytes on the wire, because that is the thing the retransmission
 * path actually consults — a stack that emitted perfect options and never
 * parsed them back would pass a wire-level check and change nothing. */
static void test_a_gap_is_reported_as_blocks(void) {
    struct tcp_conn *c, *s, *l;
    static uint8_t out[6000], in[6000];
    uint32_t sent = 0, received = 0;
    fresh();
    connect_pair(&c, &s, &l);
    /* One drop, early, so that everything after it is held out of order. */
    wire.drop_once_at = 1;
    for (uint32_t i = 0; i < sizeof out; i++) {
        out[i] = (uint8_t)i;
    }
    for (uint32_t round = 0; round < 400 && received < sizeof out; round++) {
        if (sent < sizeof out) {
            int32_t n = tcp_send(c, out + sent, sizeof out - sent);
            sent += n > 0 ? (uint32_t)n : 0u;
        }
        run_ms(10);
        for (int32_t n = tcp_recv(s, in + received, sizeof in - received, false); n > 0;
             n = tcp_recv(s, in + received, sizeof in - received, false)) {
            received += (uint32_t)n;
        }
    }
    /* **The counters, not the live field.** `c->sacked_blocks` holds what
     * the *last* acknowledgement reported, and a SACK option is a complete
     * statement — so the moment the hole is filled it is correctly empty
     * again. Sampling it between rounds therefore catches it only by luck,
     * which is this project's "a detector read at the wrong moment" lesson
     * for the fourth time. The counters are cumulative and say the same
     * thing without the race.
     *
     * Both directions, named separately, because a stack can emit perfect
     * options and silently never parse them back — and that failure looks
     * right on the wire. */
    KTEST_CHECK(host_b.tcp.stats.sack_blocks_sent > 0);
    KTEST_CHECK(host_a.tcp.stats.sack_blocks_received > 0);
    /* And the stream is still correct, which is the point: SACK is an
     * improvement on recovery, never a change to what arrives. */
    KTEST_CHECK(received == sizeof out && memcmp(in, out, sizeof out) == 0);
}

/* A block the sender never sent must be discarded.
 *
 * A peer can claim anything, and a block above `snd_nxt` accepted literally
 * would shorten a retransmission — potentially to nothing, which is a stall
 * a remote host could cause on purpose. Checked by hand rather than over the
 * wire, because no cooperating peer produces it. */
static void test_a_block_beyond_what_was_sent_is_ignored(void) {
    struct tcp_conn *c, *s, *l;
    fresh();
    connect_pair(&c, &s, &l);
    KTEST_CHECK(tcp_send(c, (const uint8_t *)"hello", 5) == 5);
    run_ms(100);
    {
        /* Three blocks: one entirely in the future, one inverted, and one
         * already covered by the cumulative acknowledgement. None may
         * survive. */
        struct tcp_seg seg = {.flags = TCP_ACK, .ack = c->snd_una, .wnd = 4096u, .sack_blocks = 3u};
        seg.sack_left[0] = c->snd_nxt + 1000u;
        seg.sack_right[0] = c->snd_nxt + 2000u;
        seg.sack_left[1] = c->snd_nxt;
        seg.sack_right[1] = c->snd_una; /* right at or below left: inverted */
        seg.sack_left[2] = c->snd_una - 100u;
        seg.sack_right[2] = c->snd_una;
        tcp_take_sack_blocks(c, &seg);
        KTEST_CHECK(c->sacked_blocks == 0);
    }
}

/* Duplicates and reordering must not corrupt the stream. */
static void test_duplicates_and_reordering(void) {
    struct tcp_conn *c, *s, *l;
    static uint8_t out[8000], in[8000];
    uint32_t sent = 0, received = 0;
    fresh();
    connect_pair(&c, &s, &l);
    wire.dup_every = 3;
    wire.reorder = true;
    for (uint32_t i = 0; i < sizeof out; i++) {
        out[i] = (uint8_t)(i * 7u);
    }
    for (uint32_t round = 0; round < 1000 && received < sizeof out; round++) {
        if (sent < sizeof out) {
            int32_t n = tcp_send(c, out + sent, sizeof out - sent);
            sent += n > 0 ? (uint32_t)n : 0u;
        }
        run_ms(50);
        for (int32_t n = tcp_recv(s, in + received, sizeof in - received, false); n > 0;
             n = tcp_recv(s, in + received, sizeof in - received, false)) {
            received += (uint32_t)n;
        }
    }
    KTEST_CHECK(received == sizeof out && memcmp(in, out, sizeof out) == 0);
}

/* A segment that arrives before its turn is kept, not thrown away.
 *
 * The stack's own counters are the evidence: with reordering on, segments
 * must be **held** rather than dropped, and the stream must still arrive
 * whole. Before the reassembly queue existed every one of these was a drop
 * and a resend, which is correct and costs a round trip per loss. */
static void test_early_segments_are_held(void) {
    struct tcp_conn *c, *s, *l;
    static uint8_t out[8000], in[8000];
    uint32_t sent = 0, received = 0;
    fresh();
    connect_pair(&c, &s, &l);
    wire.reorder = true;
    for (uint32_t i = 0; i < sizeof out; i++) {
        out[i] = (uint8_t)(i * 11u + 3u);
    }
    for (uint32_t round = 0; round < 1000 && received < sizeof out; round++) {
        if (sent < sizeof out) {
            int32_t n = tcp_send(c, out + sent, sizeof out - sent);
            sent += n > 0 ? (uint32_t)n : 0u;
        }
        run_ms(50);
        for (int32_t n = tcp_recv(s, in + received, sizeof in - received, false); n > 0;
             n = tcp_recv(s, in + received, sizeof in - received, false)) {
            received += (uint32_t)n;
        }
    }
    KTEST_CHECK(received == sizeof out && memcmp(in, out, sizeof out) == 0);
    KTEST_CHECK(host_b.tcp.stats.held_out_of_order > 0);
}

/* Congestion control: the window starts at ten segments, grows while
 * acknowledgements come back, and is **halved** by a loss rather than
 * carrying on regardless. Sending what the peer's window allows and
 * nothing else — which is what this replaces — is right on a cable with
 * nothing on it and wrong on anything shared. */
static void test_the_window_grows_and_a_loss_halves_it(void) {
    struct tcp_conn *c, *s, *l;
    static uint8_t out[16000];
    uint32_t sent = 0, received = 0, grown;
    static uint8_t in[16000];
    fresh();
    connect_pair(&c, &s, &l);
    KTEST_CHECK(c->cwnd == 10u * TCP_MSS); /* RFC 6928's initial window */
    for (uint32_t round = 0; round < 200 && sent < sizeof out; round++) {
        int32_t n = tcp_send(c, out + sent, sizeof out - sent);
        sent += n > 0 ? (uint32_t)n : 0u;
        run_ms(50);
        for (int32_t got = tcp_recv(s, in + received, sizeof in - received, false); got > 0;
             got = tcp_recv(s, in + received, sizeof in - received, false)) {
            received += (uint32_t)got;
        }
    }
    grown = c->cwnd;
    KTEST_CHECK(grown > 10u * TCP_MSS); /* it opened as data got through */
    /* Now lose everything until the timer fires: the window must collapse
     * to one segment and the threshold to half of what was outstanding. */
    wire.drop_every = 1; /* nothing gets through from here on */
    (void)tcp_send(c, out, 4000);
    run_ms(5000);
    KTEST_CHECK(c->cwnd == TCP_MSS);
    KTEST_CHECK(c->ssthresh < grown);
    KTEST_CHECK(c->ssthresh >= 2u * TCP_MSS); /* and never below two */
}

static void test_peek_leaves_the_data(void) {
    struct tcp_conn *c, *s, *l;
    uint8_t in[16];
    fresh();
    connect_pair(&c, &s, &l);
    KTEST_CHECK(tcp_send(c, "abcdef", 6) == 6);
    run_ms(200);
    KTEST_CHECK(tcp_recv(s, in, 3, true) == 3 && memcmp(in, "abc", 3) == 0);
    KTEST_CHECK(tcp_recv(s, in, sizeof in, false) == 6 && memcmp(in, "abcdef", 6) == 0);
    KTEST_CHECK(tcp_recv(s, in, sizeof in, false) == KERR_AGAIN);
}

/* An orderly close from each side, and the end of stream that follows. */
static void test_close_sequence(void) {
    struct tcp_conn *c, *s, *l;
    uint8_t in[8];
    fresh();
    connect_pair(&c, &s, &l);
    KTEST_CHECK(tcp_send(c, "bye", 3) == 3);
    KTEST_CHECK(tcp_close(c) == KERR_OK);
    run_ms(300);
    KTEST_CHECK(s->state == TCP_CLOSE_WAIT && s->fin_seen);
    KTEST_CHECK(tcp_recv(s, in, sizeof in, false) == 3);   /* the data before the FIN */
    KTEST_CHECK(tcp_recv(s, in, sizeof in, false) == 0);   /* then end of stream */
    KTEST_CHECK(c->state == TCP_FIN_WAIT_2);
    KTEST_CHECK(tcp_close(s) == KERR_OK);
    run_ms(300);
    KTEST_CHECK(s->state == TCP_CLOSED);
    KTEST_CHECK(c->state == TCP_TIME_WAIT);
    run_ms(TCP_TIME_WAIT_MS + 100u);
    KTEST_CHECK(c->state == TCP_CLOSED);
}

/* Both ends close at once: each sends its FIN before it has seen the
 * other's. Both must pass through CLOSING to TIME_WAIT and then be gone.
 * On the board this pair over 127.0.0.1 stayed CLOSING / LAST_ACK for ever,
 * trading segments, until the table was full and no connection could open
 * (2026-12-16, test/hil/stress.py). `drop` loses every n-th frame. */
static void simultaneous_close(uint32_t drop, bool with_data) {
    struct tcp_conn *c, *s, *l;
    fresh();
    connect_pair(&c, &s, &l);
    wire.drop_every = drop;
    if (with_data) {
        KTEST_CHECK(tcp_send(c, "ping", 4) == 4);
        KTEST_CHECK(tcp_send(s, "pong", 4) == 4);
    }
    KTEST_CHECK(tcp_close(c) == KERR_OK);
    KTEST_CHECK(tcp_close(s) == KERR_OK);
    run_ms(drop != 0 ? 20000u : 300u);
    KTEST_CHECK(c->state == TCP_TIME_WAIT || c->state == TCP_CLOSED);
    KTEST_CHECK(s->state == TCP_TIME_WAIT || s->state == TCP_CLOSED);
    run_ms(TCP_TIME_WAIT_MS + 100u);
    KTEST_CHECK(c->state == TCP_CLOSED);
    KTEST_CHECK(s->state == TCP_CLOSED);
}

static void test_simultaneous_close(void) {
    simultaneous_close(0, false);
}

static void test_simultaneous_close_with_data(void) {
    simultaneous_close(0, true);
}

static void test_simultaneous_close_on_a_lossy_wire(void) {
    simultaneous_close(3, true);
}

/* Moves what `from` has to `to` (tcp_send takes what fits), running the
 * clock between tries; returns how many bytes moved. */
static uint32_t pass_along(struct tcp_conn *from_app, const uint8_t *data, uint32_t n, struct tcp_conn *to,
                           uint8_t *into, uint32_t *got) {
    uint32_t sent = 0;
    for (uint32_t spin = 0; spin < 2000 && (sent < n || *got < n); spin++) {
        int32_t k = sent < n ? tcp_send(from_app, data + sent, n - sent) : 0;
        int32_t r = tcp_recv(to, into + *got, n - *got, false);
        sent += k > 0 ? (uint32_t)k : 0u;
        *got += r > 0 ? (uint32_t)r : 0u;
        run_ms(10);
    }
    return sent;
}

/* Counts the table's slots in use. */
static uint32_t slots_in_use(const struct tcp_stack *s) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < TCP_MAX_CONNS; i++) {
        n += s->conns[i].used ? 1u : 0u;
    }
    return n;
}

/* The board's echo pattern over 127.0.0.1, all in one stack: a client
 * sends a block, the server echoes it, the client reads it back, then the
 * client closes and lets go (close(2)), and the server closes on EOF. On the
 * board the pairs stayed CLOSING / LAST_ACK for ever and filled the table
 * (2026-12-16, test/hil/stress.py's echostress). */
static void loopback_echo(uint32_t size, uint32_t rounds, bool half_close) {
    static uint8_t out[40000], mid[40000], back[40000];
    struct tcp_conn *l;
    fresh();
    l = tcp_alloc(&host_a.tcp);
    KTEST_CHECK(l != NULL && tcp_bind(l, 0, 7300) == KERR_OK && tcp_listen(l, 8) == KERR_OK);
    for (uint32_t r = 0; r < rounds; r++) {
        struct tcp_conn *c = tcp_alloc(&host_a.tcp), *sv;
        uint32_t got_mid = 0, got_back = 0;
        uint64_t began = clock_ms;
        for (uint32_t i = 0; i < size; i++) {
            out[i] = (uint8_t)(i * 7u + r);
        }
        KTEST_CHECK(c != NULL && tcp_connect(c, IP4(127, 0, 0, 1), 7300) == KERR_OK);
        run_ms(50);
        sv = tcp_accept(l);
        KTEST_CHECK(sv != NULL && c->state == TCP_ESTABLISHED);
        if (sv == NULL) {
            return;
        }
        KTEST_CHECK(pass_along(c, out, size, sv, mid, &got_mid) == size && got_mid == size);
        if (half_close) {
            (void)tcp_close(c);  /* shutdown(SHUT_WR): the echo still comes back */
            run_ms(20);
            KTEST_CHECK(sv->fin_seen && tcp_recv(sv, mid, 1, false) == 0);
        }
        KTEST_CHECK(pass_along(sv, mid, size, c, back, &got_back) == size && got_back == size);
        KTEST_CHECK(memcmp(out, back, size) == 0);
        /* Nothing is lost on loopback, so no round may wait for a timer. */
        KTEST_CHECK(clock_ms - began < TCP_RTO_MIN_MS);
        (void)tcp_close(c);
        tcp_detach(c);
        run_ms(20);
        (void)tcp_close(sv);
        tcp_detach(sv);
    }
    run_ms(TCP_TIME_WAIT_MS + 3000u);
    KTEST_CHECK(slots_in_use(&host_a.tcp) == 1u);  /* the listener alone */
}

/* One step of a streaming echo: the client sends what fits and half-closes
 * after its last byte, the server echoes whatever arrived and closes on EOF
 * (Go's io.Copy, then Close). Returns false once the server has closed. */
struct echo_run {
    struct tcp_conn *c, *sv;
    const uint8_t *out;
    uint8_t *mid, *back;
    uint32_t size, sent, got_mid, echoed, got_back;
    bool client_closed, server_closed;
};

static void echo_step(struct echo_run *e) {
    int32_t k;
    if (e->sent < e->size) {
        k = tcp_send(e->c, e->out + e->sent, e->size - e->sent);
        e->sent += k > 0 ? (uint32_t)k : 0u;
    }
    if (e->sent == e->size && !e->client_closed) {
        (void)tcp_close(e->c);
        e->client_closed = true;
    }
    k = tcp_recv(e->sv, e->mid + e->got_mid, e->size - e->got_mid, false);
    e->got_mid += k > 0 ? (uint32_t)k : 0u;
    if (e->echoed < e->got_mid) {
        k = tcp_send(e->sv, e->mid + e->echoed, e->got_mid - e->echoed);
        e->echoed += k > 0 ? (uint32_t)k : 0u;
    }
    if (!e->server_closed && e->sv->fin_seen && e->echoed == e->got_mid && e->got_mid == e->size) {
        (void)tcp_close(e->sv);
        tcp_detach(e->sv);
        e->server_closed = true;
    }
    k = tcp_recv(e->c, e->back + e->got_back, e->size - e->got_back, false);
    e->got_back += k > 0 ? (uint32_t)k : 0u;
}

/* The board's echostress exactly: both directions at once, the client's
 * half-close while the echo is still coming back. 32 KiB over 127.0.0.1
 * ended in "connection reset by peer" on the board (2026-12-16). */
static void loopback_streaming_echo(uint32_t size, uint32_t rounds) {
    static uint8_t out[40000], mid[40000], back[40000];
    struct tcp_conn *l;
    fresh();
    l = tcp_alloc(&host_a.tcp);
    KTEST_CHECK(l != NULL && tcp_bind(l, 0, 7300) == KERR_OK && tcp_listen(l, 8) == KERR_OK);
    for (uint32_t r = 0; r < rounds; r++) {
        struct echo_run e = {.out = out, .mid = mid, .back = back, .size = size};
        for (uint32_t i = 0; i < size; i++) {
            out[i] = (uint8_t)(i * 13u + r);
        }
        e.c = tcp_alloc(&host_a.tcp);
        KTEST_CHECK(e.c != NULL && tcp_connect(e.c, IP4(127, 0, 0, 1), 7300) == KERR_OK);
        run_ms(20);
        e.sv = tcp_accept(l);
        KTEST_CHECK(e.sv != NULL);
        if (e.sv == NULL) {
            return;
        }
        for (uint32_t spin = 0; spin < 3000 && (e.got_back < size || !e.server_closed) && !e.c->reset; spin++) {
            echo_step(&e);
            run_ms(10);
        }
        KTEST_CHECK(!e.c->reset && e.server_closed);
        KTEST_CHECK(e.got_back == size && memcmp(out, back, size) == 0);
        tcp_detach(e.c);
    }
    run_ms(TCP_TIME_WAIT_MS + 3000u);
    KTEST_CHECK(slots_in_use(&host_a.tcp) == 1u);
}

static void test_loopback_streaming_echo(void) {
    loopback_streaming_echo(1000, 5);
    loopback_streaming_echo(32768, 5);
}

/* A reader that drains its buffer after the peer has finished and gone:
 * every byte, then end of file. Reading used to send a window update to the
 * reclaimed peer, whose stack answered with a reset, and the reader got
 * "connection reset" where its EOF should have been (2026-12-16, the board's
 * echostress; /proc/net/stack named the ACK that met no socket). */
static void test_a_late_reader_gets_its_eof(void) {
    static uint8_t out[30000], in[30000];
    struct tcp_conn *l, *c, *sv;
    uint32_t sent = 0, got = 0;
    fresh();
    l = tcp_alloc(&host_a.tcp);
    KTEST_CHECK(l != NULL && tcp_bind(l, 0, 7301) == KERR_OK && tcp_listen(l, 4) == KERR_OK);
    c = tcp_alloc(&host_a.tcp);
    KTEST_CHECK(c != NULL && tcp_connect(c, IP4(127, 0, 0, 1), 7301) == KERR_OK);
    run_ms(20);
    sv = tcp_accept(l);
    KTEST_CHECK(sv != NULL);
    if (sv == NULL) {
        return;
    }
    (void)tcp_close(c);  /* the client half-closes first, as echostress does */
    memset(out, 0x5a, sizeof out);
    for (uint32_t spin = 0; spin < 500 && sent < sizeof out; spin++) {
        int32_t k = tcp_send(sv, out + sent, (uint32_t)sizeof out - sent);
        sent += k > 0 ? (uint32_t)k : 0u;
        run_ms(10);
    }
    (void)tcp_close(sv);
    tcp_detach(sv);
    run_ms(500);  /* the server's FIN is acknowledged and its slot reclaimed */
    KTEST_CHECK(slots_in_use(&host_a.tcp) == 2u);  /* listener + the reader */
    for (int32_t k = 1; k > 0;) {
        k = tcp_recv(c, in + got, (uint32_t)sizeof in - got, false);
        got += k > 0 ? (uint32_t)k : 0u;
        run_ms(10);
        KTEST_CHECK(k >= 0);
    }
    KTEST_CHECK(got == sizeof out);
    KTEST_CHECK(host_a.tcp.stats.resets_sent == 0u);
    KTEST_CHECK(tcp_recv(c, in, 1, false) == 0);
}

static void test_loopback_echo_small(void) {
    loopback_echo(1000, 5, false);
}

static void test_loopback_echo_large(void) {
    loopback_echo(32768, 5, false);
}

static void test_loopback_echo_after_a_half_close(void) {
    loopback_echo(1000, 5, true);
    loopback_echo(32768, 5, true);
}

static void test_write_after_close_is_refused(void) {
    struct tcp_conn *c, *s, *l;
    fresh();
    connect_pair(&c, &s, &l);
    KTEST_CHECK(tcp_close(c) == KERR_OK);
    KTEST_CHECK(tcp_send(c, "x", 1) == TCP_EPIPE);
    run_ms(200);
    KTEST_CHECK(tcp_send(s, "y", 1) == 1);  /* the other direction still works */
    run_ms(200);
}

/* Freeing an established connection resets the peer rather than leaving
 * it waiting for a FIN that will never come. */
static void test_free_resets_the_peer(void) {
    struct tcp_conn *c, *s, *l;
    fresh();
    connect_pair(&c, &s, &l);
    tcp_free(c);
    run_ms(200);
    KTEST_CHECK(s->state == TCP_CLOSED && s->error == TCP_ECONNRESET);
}

/* The window closes when the reader does not read, and opens again when
 * it does: flow control, not a dropped stream. */
static void test_flow_control(void) {
    struct tcp_conn *c, *s, *l;
    static uint8_t out[TCP_RX_BUF * 2], in[TCP_RX_BUF];
    uint32_t sent = 0, received = 0;
    fresh();
    connect_pair(&c, &s, &l);
    for (uint32_t i = 0; i < sizeof out; i++) {
        out[i] = (uint8_t)i;
    }
    for (uint32_t round = 0; round < 50; round++) {
        int32_t n = tcp_send(c, out + sent, sizeof out - sent);
        sent += n > 0 ? (uint32_t)n : 0u;
        run_ms(50);
    }
    KTEST_CHECK(s->rx_len == TCP_RX_BUF);           /* the reader's queue is full */
    KTEST_CHECK(c->snd_wnd == 0 || tcp_unsent(c) > 0);  /* so the sender stopped */
    for (uint32_t round = 0; round < 200 && received < sizeof out; round++) {
        int32_t n = tcp_recv(s, in, sizeof in, false);
        received += n > 0 ? (uint32_t)n : 0u;
        n = tcp_send(c, out + sent, sizeof out - sent);
        sent += n > 0 ? (uint32_t)n : 0u;
        run_ms(50);
    }
    KTEST_CHECK(received == sizeof out);
}

static void test_listener_backlog(void) {
    struct tcp_conn *l, *clients[6];
    uint32_t accepted = 0;
    fresh();
    l = tcp_alloc(&host_b.tcp);
    KTEST_CHECK(tcp_bind(l, 0, 80) == KERR_OK && tcp_listen(l, 2) == KERR_OK);
    for (uint32_t i = 0; i < 6; i++) {
        clients[i] = tcp_alloc(&host_a.tcp);
        if (clients[i] != NULL) {
            (void)tcp_connect(clients[i], B_IP, 80);
        }
        run_ms(100);
    }
    while (tcp_accept(l) != NULL) {
        accepted++;
    }
    KTEST_CHECK(accepted <= 2 && accepted >= 1);
    KTEST_CHECK(host_b.tcp.stats.drop_backlog_full > 0);
}

static void test_bind_conflicts(void) {
    struct tcp_conn *a, *b;
    fresh();
    a = tcp_alloc(&host_b.tcp);
    b = tcp_alloc(&host_b.tcp);
    KTEST_CHECK(tcp_bind(a, 0, 80) == KERR_OK && tcp_listen(a, 1) == KERR_OK);
    KTEST_CHECK(tcp_bind(b, 0, 80) == KERR_EXIST);
    KTEST_CHECK(tcp_bind(b, 0, 81) == KERR_OK);
    KTEST_CHECK(tcp_bind(b, 0, 82) == KERR_INVAL);  /* already bound */
}

static void test_table_exhaustion(void) {
    uint32_t n = 0;
    fresh();
    while (tcp_alloc(&host_a.tcp) != NULL) {
        n++;
    }
    KTEST_CHECK(n == TCP_MAX_CONNS);
    KTEST_CHECK(tcp_alloc(&host_a.tcp) == NULL);
}

/* A full table of closed connections still lingering in TIME_WAIT gives
 * up the one nearest its end, as Linux does when its time-wait buckets run
 * out; one a socket still holds is never taken. At ~50 loopback connections
 * a second on the board, 2 s of TIME_WAIT filled all 64 slots and every
 * socket() failed ENOMEM (2026-12-16, echostress). */
static void test_a_full_table_recycles_time_wait(void) {
    struct tcp_conn *all[TCP_MAX_CONNS], *c;
    fresh();
    for (uint32_t i = 0; i < TCP_MAX_CONNS; i++) {
        all[i] = tcp_alloc(&host_a.tcp);
        KTEST_CHECK(all[i] != NULL);
        all[i]->state = TCP_TIME_WAIT;
        all[i]->linger_at_ms = clock_ms + 1000u + (TCP_MAX_CONNS - i);  /* the last one ends first */
    }
    KTEST_CHECK(tcp_alloc(&host_a.tcp) == NULL);  /* every one still has an owner */
    all[3]->detached = true;
    all[TCP_MAX_CONNS - 1]->detached = true;
    c = tcp_alloc(&host_a.tcp);
    KTEST_CHECK(c == all[TCP_MAX_CONNS - 1] && c->state == TCP_CLOSED && !c->detached);
    KTEST_CHECK(host_a.tcp.stats.time_wait_recycled == 1u);
    KTEST_CHECK(tcp_alloc(&host_a.tcp) == all[3]);
    KTEST_CHECK(tcp_alloc(&host_a.tcp) == NULL);
}

/* An ownerless connection whose peer acknowledged our FIN and then vanished
 * (never sent its own) is given up after TCP_FIN_WAIT_2_MS, as Linux's
 * tcp_fin_timeout; it used to hold its slot for ever, and the 2026-12-16
 * load test filled the table with them (K19). One with an owner waits: the
 * program may still be reading. */
static void test_an_orphan_fin_wait_2_is_given_up(void) {
    struct tcp_conn *c, *s, *l;
    fresh();
    connect_pair(&c, &s, &l);
    KTEST_CHECK(tcp_close(c) == KERR_OK);
    run_ms(300);
    KTEST_CHECK(c->state == TCP_FIN_WAIT_2 && s->state == TCP_CLOSE_WAIT);
    run_ms(TCP_FIN_WAIT_2_MS + 1000u);
    KTEST_CHECK(c->used && c->state == TCP_FIN_WAIT_2);  /* owned: still waiting */
    tcp_detach(c);
    run_ms(TCP_FIN_WAIT_2_MS / 2u);
    KTEST_CHECK(c->used);
    run_ms(TCP_FIN_WAIT_2_MS / 2u + 1000u);
    KTEST_CHECK(!c->used && host_a.tcp.stats.fin_wait_2_expired == 1u);
}

static void test_poll_bits(void) {
    struct tcp_conn *c, *s, *l;
    uint8_t in[8];
    fresh();
    connect_pair(&c, &s, &l);
    KTEST_CHECK((tcp_poll(c) & TCP_POLL_OUT) != 0 && (tcp_poll(c) & TCP_POLL_IN) == 0);
    KTEST_CHECK(tcp_poll(l) == 0);  /* its one connection was accepted */
    KTEST_CHECK(tcp_send(c, "hi", 2) == 2);
    run_ms(200);
    KTEST_CHECK((tcp_poll(s) & TCP_POLL_IN) != 0);
    KTEST_CHECK(tcp_recv(s, in, sizeof in, false) == 2);
    KTEST_CHECK((tcp_poll(s) & TCP_POLL_IN) == 0);
    tcp_free(c);
    run_ms(200);
    KTEST_CHECK((tcp_poll(s) & TCP_POLL_ERR) != 0);
}

/* A peer that has finished sending leaves a connection that can be read to
 * its end and still written: readable and RDHUP, not hung up. Hung up is
 * both ways shut. */
static void test_a_half_close_is_not_a_hang_up(void) {
    struct tcp_conn *c, *s, *l;
    uint8_t in[8];
    fresh();
    connect_pair(&c, &s, &l);
    KTEST_CHECK(tcp_send(s, "bye", 3) == 3);
    KTEST_CHECK(tcp_close(s) == KERR_OK);
    run_ms(300);
    KTEST_CHECK(c->state == TCP_CLOSE_WAIT);
    KTEST_CHECK((tcp_poll(c) & (TCP_POLL_IN | TCP_POLL_RDHUP)) == (TCP_POLL_IN | TCP_POLL_RDHUP));
    KTEST_CHECK((tcp_poll(c) & TCP_POLL_HUP) == 0 && (tcp_poll(c) & TCP_POLL_OUT) != 0);
    KTEST_CHECK(tcp_recv(c, in, sizeof in, false) == 3 && tcp_recv(c, in, sizeof in, false) == 0);
    KTEST_CHECK((tcp_poll(c) & TCP_POLL_HUP) == 0); /* read to its end: still not hung up */
    KTEST_CHECK(tcp_send(c, "ok", 2) == 2);         /* and it can still be written */
    KTEST_CHECK(tcp_close(c) == KERR_OK);
    KTEST_CHECK((tcp_poll(c) & TCP_POLL_HUP) != 0); /* our side shut too */
}

static uint32_t notified;

static void count_notify(void *self, struct tcp_conn *c) {
    (void)self;
    (void)c;
    notified++;
}

/* **An acknowledgement that frees send space tells the owner.** A writer
 * that filled the buffer waits for "writable"; nothing else announces it.
 * Without this, a Go server writing a 42 KB stylesheet waited out its
 * poller's timer between every window — 1 to 26 seconds a page. */
static void test_an_ack_that_frees_room_notifies(void) {
    struct tcp_conn *c, *s, *l;
    static uint8_t out[TCP_TX_BUF];
    fresh();
    connect_pair(&c, &s, &l);
    KTEST_CHECK(tcp_send(c, out, sizeof out) == (int32_t)sizeof out);
    KTEST_CHECK((tcp_poll(c) & TCP_POLL_OUT) == 0); /* full: the writer waits */
    c->notify = count_notify;
    notified = 0;
    run_ms(50);
    KTEST_CHECK((tcp_poll(c) & TCP_POLL_OUT) != 0);
    KTEST_CHECK(notified > 0);
}

/* The deadline names the timer: nothing for idle connections, the
 * retransmit while data is unacknowledged, nothing again once it is. */
static void test_the_deadline_names_the_timer(void) {
    struct tcp_conn *c, *s, *l;
    fresh();
    KTEST_CHECK(tcp_next_deadline_ms(&host_a.tcp) == 0);
    connect_pair(&c, &s, &l);
    run_ms(50);
    KTEST_CHECK(tcp_next_deadline_ms(&host_a.tcp) == 0 && tcp_next_deadline_ms(&host_b.tcp) == 0);
    KTEST_CHECK(tcp_send(c, "deadline", 8) == 8);
    KTEST_CHECK(c->rto_at_ms != 0 && tcp_next_deadline_ms(&host_a.tcp) == c->rto_at_ms);
    run_ms(50);
    KTEST_CHECK(tcp_next_deadline_ms(&host_a.tcp) == 0);
}

/* **Ticked only at its deadline**, a lost segment is still resent: the
 * clock jumps straight to what the stack asked for, with no 10 ms tick in
 * between — which is how the kernel drives it once the beat is gone. A
 * deadline that forgot the retransmit would leave the bytes lost. */
static void test_a_lost_segment_is_resent_at_its_deadline_alone(void) {
    struct tcp_conn *c, *s, *l;
    uint8_t in[16];
    uint64_t due;
    fresh();
    connect_pair(&c, &s, &l);
    run_ms(50);
    wire.drop_once_at = 1;
    KTEST_CHECK(tcp_send(c, "resent at its due", 17) == 17);
    wire_pump();
    KTEST_CHECK(wire.dropped == 1 && tcp_recv(s, in, sizeof in, false) <= 0);
    due = tcp_next_deadline_ms(&host_a.tcp);
    KTEST_CHECK(due > clock_ms);
    clock_ms = due;
    tcp_tick(&host_a.tcp, clock_ms);
    wire_pump();
    KTEST_CHECK(tcp_recv(s, in, sizeof in, false) == 16 && memcmp(in, "resent at its du", 16) == 0);
}

int main(void) {
    KTEST_RUN(test_the_deadline_names_the_timer);
    KTEST_RUN(test_a_lost_segment_is_resent_at_its_deadline_alone);
    KTEST_RUN(test_handshake);
    KTEST_RUN(test_refused_when_nobody_listens);
    KTEST_RUN(test_connect_times_out_when_silent);
    KTEST_RUN(test_data_both_ways);
    KTEST_RUN(test_stream_larger_than_the_buffer);
    KTEST_RUN(test_stream_survives_loss);
    KTEST_RUN(test_sack_is_negotiated_both_ways);
    KTEST_RUN(test_a_gap_is_reported_as_blocks);
    KTEST_RUN(test_a_block_beyond_what_was_sent_is_ignored);
    KTEST_RUN(test_duplicates_and_reordering);
    KTEST_RUN(test_early_segments_are_held);
    KTEST_RUN(test_the_window_grows_and_a_loss_halves_it);
    KTEST_RUN(test_peek_leaves_the_data);
    KTEST_RUN(test_close_sequence);
    KTEST_RUN(test_simultaneous_close);
    KTEST_RUN(test_simultaneous_close_with_data);
    KTEST_RUN(test_simultaneous_close_on_a_lossy_wire);
    KTEST_RUN(test_loopback_echo_small);
    KTEST_RUN(test_loopback_echo_large);
    KTEST_RUN(test_loopback_echo_after_a_half_close);
    KTEST_RUN(test_loopback_streaming_echo);
    KTEST_RUN(test_a_late_reader_gets_its_eof);
    KTEST_RUN(test_write_after_close_is_refused);
    KTEST_RUN(test_free_resets_the_peer);
    KTEST_RUN(test_flow_control);
    KTEST_RUN(test_listener_backlog);
    KTEST_RUN(test_bind_conflicts);
    KTEST_RUN(test_table_exhaustion);
    KTEST_RUN(test_a_full_table_recycles_time_wait);
    KTEST_RUN(test_an_orphan_fin_wait_2_is_given_up);
    KTEST_RUN(test_segments_no_larger_than_the_peer_takes);
    KTEST_RUN(test_what_a_peer_says_of_its_segments_is_bounded);
    KTEST_RUN(test_poll_bits);
    KTEST_RUN(test_a_half_close_is_not_a_hang_up);
    KTEST_RUN(test_an_ack_that_frees_room_notifies);
    return ktest_failures();
}
