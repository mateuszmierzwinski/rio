/* portq — a port's queue of messages (plan X1.3, docs/kernel/ports.md §4).
 *
 * The accounting of a port, without the kernel: a message's bytes and its
 * handles, the limits a sender cannot pass, and how much the queue holds.
 * Memory and the handles themselves are ports, so this is pure and attacked on
 * the host (test/cve/portq_cve_test.c). Callers hold the kernel lock.
 *
 * Limits (Matt, 2026-12-22): a queue holds 128 messages or 2 MiB, whichever
 * comes first; a message is at most 64 KiB and 28 handles. Every message is
 * charged PORTQ_OVERHEAD bytes besides its own, so that empty messages fill a
 * queue too: kernel memory per port is bounded by the limits, never by how
 * many a sender sends.
 *
 * **A handle is never dropped silently.** One that leaves the queue other than
 * by being received (the queue cleared, a message freed) is given to
 * `let_go`, which gives its reference back. */
#ifndef MINIKERN_CORE_PORTQ_H
#define MINIKERN_CORE_PORTQ_H

#include <stdbool.h>
#include <stdint.h>

#define PORTQ_MESSAGES_MAX 128u
#define PORTQ_BYTES_MAX (2u << 20)
#define PORTQ_MESSAGE_BYTES_MAX 65536u
#define PORTQ_HANDLES_MAX 28u
#define PORTQ_OVERHEAD 256u /* about a message's record: charged per message */

struct portq_message {
    struct portq_message *next;
    uint32_t code;
    uint32_t bytes;
    uint32_t handles;
    void *handle[PORTQ_HANDLES_MAX];
    uint8_t data[];
};

struct portq_ports {
    void *(*alloc)(uint32_t bytes); /* NULL without memory; need not be zeroed */
    void (*release)(void *p);
    void (*let_go)(void *handle);   /* a handle nobody will receive */
};

struct portq {
    struct portq_message *head, *tail;
    uint32_t messages;
    uint32_t bytes; /* charged: each message's bytes and PORTQ_OVERHEAD */
};

void portq_init(struct portq *q);

/* KERR_MSGSIZE for a message past 64 KiB or 28 handles, else 0. */
int portq_check(uint32_t bytes, uint32_t handles);

/* Whether a message of `bytes` would be taken now. */
bool portq_has_room(const struct portq *q, uint32_t bytes);

/* A message with room for `bytes`, no handles yet; NULL past the limits or
 * without memory. */
struct portq_message *portq_new(const struct portq_ports *p, uint32_t code, uint32_t bytes);

/* Adds a handle; KERR_MSGSIZE when the message has 28. The message owns it
 * from then on, also on its way out by `portq_free`. */
int portq_add_handle(struct portq_message *m, void *handle);

/* Gives back each handle still in m (to `let_go`), then m. */
void portq_free(const struct portq_ports *p, struct portq_message *m);

/* Queues m at the tail: KERR_AGAIN when the queue has no room for it now
 * (m stays the caller's). */
int portq_push(struct portq *q, struct portq_message *m);

/* The oldest message, left in the queue; NULL when empty. */
struct portq_message *portq_peek(const struct portq *q);

/* Takes the oldest message out; NULL when empty. The caller owns it. */
struct portq_message *portq_pop(struct portq *q);

/* Puts m back at the head, as it was before `portq_pop`: a receive that
 * could not hand it over. Taken whatever the room, as it was in the queue a
 * moment ago; a sender may have used that room meanwhile, so the queue can be
 * over its limits by the messages its receivers have out, never more. */
void portq_return(struct portq *q, struct portq_message *m);

/* The bytes m is charged in a queue: its own and PORTQ_OVERHEAD. */
uint32_t portq_charge(const struct portq_message *m);

/* Frees every message, handles given back: a receiver that went. */
void portq_clear(struct portq *q, const struct portq_ports *p);

#endif
