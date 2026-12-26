/* net_tcp — the connection table, the state machine and the input path.
 * Segment output and the timers are in net_tcp_out.c. */
#include "core/errno.h"
#include "core/net/tcp_internal.h"

/* Tells the owner (a socket) that something changed. */
void tcp_changed(struct tcp_conn *c) {
    if (c->notify != NULL) {
        c->notify(c->notify_self, c);
    }
}

void tcp_enter(struct tcp_conn *c, enum tcp_state state) {
    c->state = state;
    if (state == TCP_TIME_WAIT) {
        c->linger_at_ms = c->stack->now_ms + TCP_TIME_WAIT_MS;
    }
    tcp_changed(c);
}

/* Ends a connection with an error a blocked caller can see. */
void tcp_fail(struct tcp_conn *c, int error) {
    c->error = error;
    c->reset = true;
    tcp_cancel_timer(c);
    tcp_enter(c, TCP_CLOSED);
}

int tcp_init(struct tcp_stack *s, struct netif *nif, uint32_t seed) {
    struct ip_handler h;
    net_zero(s, sizeof *s);
    s->nif = nif;
    s->iss = seed;
    s->now_ms = nif->now_ms;
    h = (struct ip_handler){.input = tcp_input_packet, .self = s, .input6 = tcp_input_packet6};
    return net_ip_register(nif, IPPROTO_TCP, &h);
}

/* A free slot, or NULL. */
static struct tcp_conn *free_slot(struct tcp_stack *s) {
    for (uint32_t i = 0; i < TCP_MAX_CONNS; i++) {
        if (!s->conns[i].used) {
            return &s->conns[i];
        }
    }
    return NULL;
}

/* The ownerless TIME_WAIT connection nearest its end, given up so the table
 * has room, or NULL. TIME_WAIT only absorbs a peer's stray segments; Linux
 * drops the lingering record too when its time-wait buckets run out. One a
 * socket still holds is never taken. Without this, ~50 loopback connections
 * a second filled all 64 slots with closed connections and every socket()
 * failed ENOMEM (2026-12-16). */
static struct tcp_conn *recycle_time_wait(struct tcp_stack *s) {
    struct tcp_conn *oldest = NULL;
    for (uint32_t i = 0; i < TCP_MAX_CONNS; i++) {
        struct tcp_conn *c = &s->conns[i];
        if (c->used && c->detached && c->state == TCP_TIME_WAIT &&
            (oldest == NULL || c->linger_at_ms < oldest->linger_at_ms)) {
            oldest = c;
        }
    }
    if (oldest != NULL) {
        s->stats.time_wait_recycled++;
        tcp_free(oldest);
    }
    return oldest;
}

static void note_how_many_are_used(struct tcp_stack *s) {
    uint32_t used = 0;
    for (uint32_t i = 0; i < TCP_MAX_CONNS; i++) {
        used += s->conns[i].used ? 1u : 0u;
    }
    s->stats.most_in_use = used > s->stats.most_in_use ? used : s->stats.most_in_use;
}

struct tcp_conn *tcp_alloc(struct tcp_stack *s) {
    struct tcp_conn *c = free_slot(s);
    c = c != NULL ? c : recycle_time_wait(s);
    if (c == NULL) {
        s->stats.table_full++;
        return NULL;
    }
    net_zero(c, sizeof *c);
    c->used = true;
    note_how_many_are_used(s);
    c->stack = s;
    c->state = TCP_CLOSED;
    c->families = TCP_FAMILY_V4;
    c->rto_ms = TCP_RTO_MIN_MS;
    c->snd_wnd = TCP_MSS;  /* until the peer tells us its window */
    /* Ten segments to start with, as RFC 6928 settled on: one was chosen
     * when a round trip cost a second, and on anything modern it spends
     * three round trips discovering that the path is fine. The threshold
     * starts out of the way, so the first loss is what sets it. */
    c->cwnd = 10u * TCP_MSS;
    c->ssthresh = 0xffffffffu;
    return c;
}

/* Drops a connection from its listener's backlog, if it is in one. */
static void unlink_backlog(struct tcp_conn *c) {
    struct tcp_conn *l = c->listener;
    if (l == NULL) {
        return;
    }
    for (uint32_t i = 0; i < l->backlog_len; i++) {
        if (l->backlog[i] == c) {
            l->backlog[i] = l->backlog[--l->backlog_len];
            break;
        }
    }
    c->listener = NULL;
}

void tcp_detach(struct tcp_conn *c) {
    if (c == NULL || !c->used) {
        return;
    }
    c->notify = NULL;
    if (c->state == TCP_CLOSED || c->state == TCP_LISTEN) {
        tcp_free(c); /* nothing left to finish */
        return;
    }
    c->detached = true;
}

void tcp_free(struct tcp_conn *c) {
    if (c == NULL || !c->used) {
        return;
    }
    if (c->state != TCP_CLOSED && c->state != TCP_LISTEN && c->state != TCP_TIME_WAIT) {
        (void)tcp_emit(c, c->snd_nxt, TCP_RST | TCP_ACK, NULL, 0, false);  /* abort what is left */
    }
    for (uint32_t i = 0; i < c->backlog_len; i++) {
        c->backlog[i]->listener = NULL;
        tcp_free(c->backlog[i]);
    }
    unlink_backlog(c);
    c->used = false;
    c->detached = false;
    c->state = TCP_CLOSED;
    c->notify = NULL;
}

/* True when some other connection already holds this local port. */
static bool port_taken(const struct tcp_stack *s, const struct tcp_conn *self, ip4_t ip, uint16_t port) {
    for (uint32_t i = 0; i < TCP_MAX_CONNS; i++) {
        const struct tcp_conn *c = &s->conns[i];
        if (c == self || !c->used || c->local_port != port) {
            continue;
        }
        if (c->state == TCP_LISTEN && (c->local_ip == 0 || ip == 0 || c->local_ip == ip)) {
            return true;
        }
    }
    return false;
}

int tcp_bind(struct tcp_conn *c, ip4_t ip, uint16_t port) {
    if (c->state != TCP_CLOSED || c->local_port != 0) {
        return KERR_INVAL;
    }
    if (port != 0 && port_taken(c->stack, c, ip, port)) {
        return KERR_EXIST;
    }
    c->local_ip = ip;
    c->local_port = port != 0 ? port : net_udp_ephemeral(c->stack->nif);
    return c->local_port == 0 ? KERR_NOMEM : KERR_OK;
}

/* Whether c may start an open to port: closed, and with a local port. */
static int ready_to_connect(struct tcp_conn *c, uint16_t port) {
    if (c->state != TCP_CLOSED) {
        return c->state == TCP_ESTABLISHED ? KERR_EXIST : KERR_INVAL;
    }
    if (port == 0) {
        return KERR_INVAL;
    }
    if (c->local_port == 0 && tcp_bind(c, 0, 0) != KERR_OK) {
        return KERR_NOMEM;
    }
    return KERR_OK;
}

/* Sends the SYN: the remote address is set, and this is the rest. */
static int start_active_open(struct tcp_conn *c, uint16_t port) {
    c->remote_port = port;
    c->snd_una = c->stack->iss;
    c->snd_nxt = c->snd_una + 1u;  /* the SYN occupies one sequence number */
    c->stack->iss += 0x9e3779b9u;  /* a different space for the next connection */
    c->stack->stats.connections++;
    tcp_enter(c, TCP_SYN_SENT);
    tcp_arm_timer(c);
    /* The SYN's fate does not decide the connect's: a send that is waiting
     * for ARP, or a ring that is briefly full, is retried by the timer. */
    (void)tcp_emit(c, c->snd_una, TCP_SYN, NULL, 0, true);
    return KERR_OK;
}

int tcp_connect(struct tcp_conn *c, ip4_t ip, uint16_t port) {
    int rc = ip == 0 ? KERR_INVAL : ready_to_connect(c, port);
    if (rc != KERR_OK) {
        return rc;
    }
    if (c->local_ip == 0) {
        c->local_ip = net_source_for(c->stack->nif, ip);  /* loopback keeps a loopback source */
    }
    c->remote_ip = ip;
    return start_active_open(c, port);
}

int tcp_connect6(struct tcp_conn *c, const uint8_t ip[16], uint16_t port) {
    int rc = net_ip6_on_link(ip) && ip[0] != 0xff ? ready_to_connect(c, port) : KERR_NETUNREACH;
    if (rc != KERR_OK) {
        return rc;
    }
    c->v6 = true;
    c->local_ip = 0;
    net_copy(c->local_ip6, c->stack->nif->ip6_link_local, 16u);
    net_copy(c->remote_ip6, ip, 16u);
    return start_active_open(c, port);
}

int tcp_listen(struct tcp_conn *c, uint32_t backlog) {
    if (c->local_port == 0 || (c->state != TCP_CLOSED && c->state != TCP_LISTEN)) {
        return KERR_INVAL;
    }
    c->backlog_max = backlog == 0 ? 1u : (backlog < TCP_BACKLOG ? backlog : TCP_BACKLOG);
    tcp_enter(c, TCP_LISTEN);
    return KERR_OK;
}

struct tcp_conn *tcp_accept(struct tcp_conn *listener) {
    struct tcp_conn *c;
    if (listener->state != TCP_LISTEN || listener->backlog_len == 0) {
        return NULL;
    }
    c = listener->backlog[0];
    for (uint32_t i = 1; i < listener->backlog_len; i++) {
        listener->backlog[i - 1] = listener->backlog[i];
    }
    listener->backlog_len--;
    c->listener = NULL;
    return c;
}

int32_t tcp_send(struct tcp_conn *c, const void *data, uint32_t n) {
    const uint8_t *p = data;
    uint32_t room = TCP_TX_BUF - c->tx_len;
    uint32_t take = n < room ? n : room;
    if (c->reset || c->error != 0) {
        return c->error != 0 ? c->error : TCP_ECONNRESET;
    }
    if (c->state != TCP_ESTABLISHED && c->state != TCP_CLOSE_WAIT) {
        return TCP_EPIPE;
    }
    if (c->fin_queued) {
        return TCP_EPIPE;
    }
    for (uint32_t i = 0; i < take; i++) {
        c->tx[c->tx_len + i] = p[i];
    }
    c->tx_len += take;
    tcp_flush(c);
    return (int32_t)take;
}

/* Whether a read that took the free window from `before` to `after` should
 * tell the peer (receive-side silly-window avoidance, RFC 1122 4.2.3.3):
 * when the window was shut, or when it has just grown past half the buffer.
 * **Not on every read**: an update per read was an ACK per few hundred
 * bytes, which filled the GMAC's eight transmit slots, and a request that
 * found them full was lost to a one-second retransmit. */
static bool window_update_worth_sending(uint32_t before, uint32_t after) {
    return (before == 0 && after > 0) || (before < TCP_RX_BUF / 2u && after >= TCP_RX_BUF / 2u);
}

/* Whether this read should tell the peer the window opened. **Never once
 * the peer's FIN has arrived**: it will send nothing more, so the update is
 * useless (Linux's tcp_cleanup_rbuf says the same), and a peer that has
 * finished and been reclaimed answers it with a reset — which turned a
 * reader's end of file into "connection reset" (2026-12-16, board
 * echostress; `tcp_test` late_reader). */
static bool should_update_window(const struct tcp_conn *c, uint32_t before) {
    return !c->fin_seen && window_update_worth_sending(before, tcp_rcv_wnd(c));
}

int32_t tcp_recv(struct tcp_conn *c, void *data, uint32_t n, bool peek) {
    uint8_t *p = data;
    uint32_t take = n < c->rx_len ? n : c->rx_len;
    if (c->rx_len == 0) {
        /* The FIN first: a stream the peer ended in order is complete, and
         * a reset that came after it does not take the end of file back
         * (Linux checks SOCK_DONE before sk_err the same way). */
        if (c->fin_seen) {
            return 0;
        }
        if (c->error != 0) {
            return c->error;
        }
        return c->state == TCP_CLOSED ? 0 : KERR_AGAIN;
    }
    for (uint32_t i = 0; i < take; i++) {
        p[i] = c->rx[i];
    }
    if (!peek) {
        uint32_t was_free = tcp_rcv_wnd(c);
        for (uint32_t i = take; i < c->rx_len; i++) {
            c->rx[i - take] = c->rx[i];
        }
        c->rx_len -= take;
        if (should_update_window(c, was_free)) {
            c->stack->stats.window_updates++;
            tcp_send_ack(c);
        }
    }
    return (int32_t)take;
}

int tcp_close(struct tcp_conn *c) {
    if (c->state == TCP_CLOSED || c->state == TCP_LISTEN) {
        tcp_enter(c, TCP_CLOSED);
        return KERR_OK;
    }
    if (c->state == TCP_SYN_SENT) {
        tcp_cancel_timer(c);
        tcp_enter(c, TCP_CLOSED);
        return KERR_OK;
    }
    c->fin_queued = true;
    tcp_flush(c);
    return KERR_OK;
}

/* Whether the peer has finished sending and so have we. Only then is a
 * connection hung up, as Linux has it: a peer that has only finished its
 * own side (a server that answers and closes) leaves a socket that is
 * readable to its end and still writable. This said HUP at the peer's FIN,
 * and Firefox dropped every such connection as broken (2026-12-24). */
static bool both_ways_shut(const struct tcp_conn *c) {
    return c->fin_seen && (c->state == TCP_CLOSING || c->state == TCP_LAST_ACK || c->state == TCP_TIME_WAIT);
}

uint32_t tcp_poll(const struct tcp_conn *c) {
    uint32_t events = 0;
    if (c->state == TCP_LISTEN) {
        return c->backlog_len > 0 ? TCP_POLL_IN : 0u;
    }
    if (c->rx_len > 0 || c->fin_seen || c->state == TCP_CLOSED) {
        events |= TCP_POLL_IN;
    }
    if ((c->state == TCP_ESTABLISHED || c->state == TCP_CLOSE_WAIT) && c->tx_len < TCP_TX_BUF) {
        events |= TCP_POLL_OUT;
    }
    if (c->fin_seen) {
        events |= TCP_POLL_RDHUP; /* the peer will send no more: what is buffered, then the end */
    }
    if (both_ways_shut(c)) {
        events |= TCP_POLL_HUP;
    }
    if (c->error != 0) {
        events |= TCP_POLL_ERR | TCP_POLL_IN;
    }
    return events;
}

bool tcp_connect_done(const struct tcp_conn *c) {
    return c->state != TCP_SYN_SENT && c->state != TCP_SYN_RECEIVED;
}

/* Whether an ownerless connection has waited its `TCP_FIN_WAIT_2_MS` in
 * FIN_WAIT_2; the wait starts at the first tick that sees it so (`linger_at_ms`,
 * which TIME_WAIT re-sets if the FIN does come). */
static bool orphan_fin_wait_2_expired(struct tcp_conn *c, uint64_t now_ms) {
    if (!c->detached || c->state != TCP_FIN_WAIT_2) {
        return false;
    }
    if (c->linger_at_ms == 0) {
        c->linger_at_ms = now_ms + TCP_FIN_WAIT_2_MS;
        return false;
    }
    return now_ms >= c->linger_at_ms;
}

void tcp_tick(struct tcp_stack *s, uint64_t now_ms) {
    s->now_ms = now_ms;
    for (uint32_t i = 0; i < TCP_MAX_CONNS; i++) {
        struct tcp_conn *c = &s->conns[i];
        if (!c->used) {
            continue;
        }
        if (c->state == TCP_TIME_WAIT && now_ms >= c->linger_at_ms) {
            tcp_enter(c, TCP_CLOSED);
            /* A detached connection that has finished is reclaimed here,
             * which is the other half of `tcp_detach`: nobody owns it, so
             * nobody else will. */
            if (c->detached) {
                tcp_free(c);
            }
            continue;
        }
        if (c->detached && c->state == TCP_CLOSED) {
            tcp_free(c);
            continue;
        }
        if (orphan_fin_wait_2_expired(c, now_ms)) {
            s->stats.fin_wait_2_expired++;
            tcp_free(c);
            continue;
        }
        if (c->rto_at_ms != 0 && now_ms >= c->rto_at_ms) {
            tcp_retransmit(c);
        }
        tcp_flush(c);
    }
}
