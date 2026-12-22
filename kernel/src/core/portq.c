#include "core/portq.h"

#include <stddef.h>

#include "core/errno.h"

void portq_init(struct portq *q) {
    q->head = NULL, q->tail = NULL;
    q->messages = 0, q->bytes = 0;
}

int portq_check(uint32_t bytes, uint32_t handles) {
    return bytes > PORTQ_MESSAGE_BYTES_MAX || handles > PORTQ_HANDLES_MAX ? KERR_MSGSIZE : 0;
}

static uint32_t charge_of(uint32_t bytes) {
    return bytes + PORTQ_OVERHEAD;
}

uint32_t portq_charge(const struct portq_message *m) {
    return charge_of(m->bytes);
}

bool portq_has_room(const struct portq *q, uint32_t bytes) {
    return bytes <= PORTQ_MESSAGE_BYTES_MAX && q->messages < PORTQ_MESSAGES_MAX &&
           q->bytes + charge_of(bytes) <= PORTQ_BYTES_MAX;
}

struct portq_message *portq_new(const struct portq_ports *p, uint32_t code, uint32_t bytes) {
    struct portq_message *m;
    if (portq_check(bytes, 0) != 0) {
        return NULL;
    }
    m = p->alloc((uint32_t)sizeof *m + bytes);
    if (m != NULL) {
        m->next = NULL, m->code = code, m->bytes = bytes, m->handles = 0;
    }
    return m;
}

int portq_add_handle(struct portq_message *m, void *handle) {
    if (m->handles >= PORTQ_HANDLES_MAX) {
        return KERR_MSGSIZE;
    }
    m->handle[m->handles++] = handle;
    return 0;
}

void portq_free(const struct portq_ports *p, struct portq_message *m) {
    for (uint32_t i = 0; i < m->handles; i++) {
        p->let_go(m->handle[i]);
    }
    m->handles = 0;
    p->release(m);
}

int portq_push(struct portq *q, struct portq_message *m) {
    if (!portq_has_room(q, m->bytes)) {
        return KERR_AGAIN;
    }
    m->next = NULL;
    if (q->tail != NULL) {
        q->tail->next = m;
    } else {
        q->head = m;
    }
    q->tail = m;
    q->messages++;
    q->bytes += charge_of(m->bytes);
    return 0;
}

struct portq_message *portq_peek(const struct portq *q) {
    return q->head;
}

struct portq_message *portq_pop(struct portq *q) {
    struct portq_message *m = q->head;
    if (m == NULL) {
        return NULL;
    }
    q->head = m->next;
    if (q->head == NULL) {
        q->tail = NULL;
    }
    m->next = NULL;
    q->messages--;
    q->bytes -= charge_of(m->bytes);
    return m;
}

void portq_return(struct portq *q, struct portq_message *m) {
    m->next = q->head;
    q->head = m;
    if (q->tail == NULL) {
        q->tail = m;
    }
    q->messages++;
    q->bytes += charge_of(m->bytes);
}

void portq_clear(struct portq *q, const struct portq_ports *p) {
    struct portq_message *m;
    while ((m = portq_pop(q)) != NULL) {
        portq_free(p, m);
    }
}
