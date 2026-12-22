/* ports — message ports that carry handles (plan X1.3, docs/kernel/ports.md).
 *
 * A port is a queue of messages (core/portq.h): up to 64 KiB of bytes and 28
 * handles each, a handle being one of the sender's open descriptors that the
 * receiver gets as a descriptor of its own. Two kinds:
 *   - **named**, from the areas policy (`port <name> owner=… send=…`, written
 *     to /dev/area-policy): `/dev/port/<name>`, opened O_RDONLY by an owner
 *     member to receive (one holder at a time, EBUSY) and O_WRONLY by a send
 *     member; membership is kernel/membership.h's, as for named areas;
 *   - **private**: `open("/dev/port-new", O_RDWR)` gives a port only its
 *     opener holds, which receives (and may send to itself).
 *
 * **Receive rights never travel.** A port's receiving descriptor sent as a
 * handle arrives as a new descriptor that may only *send* to that port: that
 * is how a reply port is handed over ("a dup of it given as a handle lets the
 * other side send", ports.md §2). A named port's receiving descriptor is
 * refused as a handle (EINVAL). So no queue can hold its own receive end, and
 * the in-flight cycles that SCM_RIGHTS must collect cannot be made (ports.md
 * §5, Matt's decision 4: refused at SEND).
 *
 *   ioctl PORT_SEND    (struct port_message)  0; blocks while the queue is full
 *   ioctl PORT_RECEIVE (struct port_message)  1 and the message, 0 at the end
 *                                              (a private port whose senders
 *                                              have all gone); blocks while empty
 *   poll                                       EPOLLIN: a message waits;
 *                                              EPOLLOUT: the queue has room
 *
 * RECEIVE with too little room for the bytes or the handles answers
 * EMSGSIZE with the needed sizes in `bytes` and `handles`, and the message
 * stays. Received handles are close-on-exec. When the receiving end closes,
 * queued messages are thrown away and their handles given back, and SEND
 * answers EPIPE. */
#ifndef MINIKERN_KERNEL_PORTS_H
#define MINIKERN_KERNEL_PORTS_H

#include <stdint.h>

#include "core/areapolicy.h"

/* Linux's _IOW / _IOWR encoding, type 0xb7, 32 bytes: our own numbers. */
#define PORT_SEND 0x4020b701u
#define PORT_RECEIVE 0xc020b702u

#define PORTS_NAMED_MAX 16u

/* What PORT_SEND and PORT_RECEIVE take: user pointers as 64-bit numbers. */
struct port_message {
    uint32_t code;    /* the sender's, carried as it is */
    uint32_t bytes;   /* SEND: the length; RECEIVE: in, room; out, the length */
    uint64_t data;    /* the bytes */
    uint32_t handles; /* SEND: how many; RECEIVE: in, room; out, how many */
    uint32_t flags;   /* 0: anything else is EINVAL, kept for later */
    uint64_t handle;  /* int32_t descriptors */
};

/* `/dev/port-new` and `/proc/ports`. */
int ports_install(void);

/* A `port` policy line applied (kernel/namedarea.c hands them over):
 * KERR_NOSPC when 16 names are taken. */
int ports_load(const struct areapolicy_line *line);

/* The port of that name dropped: opens refused, open ends kept until they
 * close. KERR_NOENT when there is none. */
int ports_drop(const char *name);

#endif
