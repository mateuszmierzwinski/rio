#include "kernel/unix_rights.h"

#include <stddef.h>

#include "core/errno.h"
#include "kernel/file.h"
#include "kernel/mem.h"
#include "kernel/socket.h"
#include "kernel/uspace.h"

/* Who has how many files in flight. A user past the table's end shares its
 * last place: bounded still, only less fairly. */
#define USERS 16u

static struct {
    uint32_t uid;
    uint32_t files;
} flying[USERS];

static uint32_t place_of(uint32_t uid) {
    uint32_t spare = USERS - 1u;
    for (uint32_t i = 0; i + 1u < USERS; i++) {
        if (flying[i].files != 0 && flying[i].uid == uid) {
            return i;
        }
        if (flying[i].files == 0 && spare == USERS - 1u) {
            spare = i;
        }
    }
    return spare;
}

static bool charge(uint32_t uid, uint32_t count) {
    uint32_t i = place_of(uid);
    if (flying[i].files + count > UNIX_INFLIGHT_MAX) {
        return false;
    }
    flying[i].uid = uid;
    flying[i].files += count;
    return true;
}

static void refund(uint32_t uid, uint32_t count) {
    uint32_t i = place_of(uid);
    flying[i].files -= count < flying[i].files ? count : flying[i].files;
}

uint32_t unix_rights_in_flight(void) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < USERS; i++) {
        n += flying[i].files;
    }
    return n;
}

/* The record's first `have` files let go, the record freed, its user
 * refunded for all it was charged. */
static void let_go(struct unix_rights *r, uint32_t have) {
    for (uint32_t i = 0; i < have; i++) {
        file_put(r->file[i]);
    }
    refund(r->uid, r->count);
    kfree(r);
}

void unix_rights_drop(struct unix_rights *r) {
    if (r != NULL) {
        let_go(r, r->count);
    }
}

struct unix_rights *unix_rights_gather(const int32_t *fds, uint32_t count, int *err) {
    struct unix_rights *r;
    uint32_t uid = uspace_euid();
    if (count == 0 || count > UNIX_RIGHTS_MAX) {
        *err = KERR_INVAL;
        return NULL;
    }
    if (!charge(uid, count)) {
        unix_collect_unreachable(); /* files in sockets nothing can reach are no reason to refuse */
        if (!charge(uid, count)) {
            *err = ETOOMANYREFS;
            return NULL;
        }
    }
    *err = KERR_OK;
    r = kzalloc(sizeof *r + count * sizeof r->file[0]);
    if (r == NULL) {
        refund(uid, count);
        *err = KERR_NOMEM;
        return NULL;
    }
    r->count = count, r->uid = uid;
    for (uint32_t i = 0; i < count; i++) {
        struct file *f = fd_get(fds[i]);
        if (f == NULL) {
            let_go(r, i);
            *err = KERR_BADF;
            return NULL;
        }
        r->file[i] = file_get(f);
    }
    return r;
}

uint32_t unix_rights_install(struct unix_rights *r, int32_t *fds, uint32_t room, bool cloexec, bool *all) {
    uint32_t done = 0, i = 0;
    for (; i < r->count && done < room; i++) {
        int fd = fd_install(r->file[i]); /* takes the file, also when it has no place for it */
        if (fd < 0) {
            i++;
            break;
        }
        fd_set_cloexec(fd, cloexec);
        fds[done++] = fd;
    }
    *all = done == r->count;
    for (; i < r->count; i++) {
        file_put(r->file[i]);
    }
    refund(r->uid, r->count);
    kfree(r);
    return done;
}
