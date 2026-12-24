/* unix_rights — open files in flight over a unix socket (SCM_RIGHTS): what
 * a `sendmsg` hands over and the matching `recvmsg` installs as descriptors
 * of its own. Firefox's processes pass every shared memory, pipe and
 * channel this way (docs/ui/firefox-port.md).
 *
 * A record holds its files for as long as they are in flight, so a file
 * sent and then closed by its sender lives until it is received or dropped.
 *
 * **Bounded, because there is no collector.** A socket's descriptor sent
 * into a socket that is then never read keeps both alive (Linux runs a
 * garbage collector for such cycles, and has had bugs in it: CVE-2021-0920;
 * and before it bounded the count, CVE-2013-4312). Here a reader that
 * closes drops what waited for it, which undoes every case but a socket
 * queued into itself or into a ring of sockets nobody holds; those stay,
 * and so each user may have at most UNIX_INFLIGHT_MAX files in flight:
 * what leaks is bounded and charged to who leaked it. */
#ifndef MINIKERN_KERNEL_UNIX_RIGHTS_H
#define MINIKERN_KERNEL_UNIX_RIGHTS_H

#include <stdbool.h>
#include <stdint.h>

#define UNIX_RIGHTS_MAX 253u    /* descriptors one message carries (Linux's SCM_MAX_FD) */
#define UNIX_INFLIGHT_MAX 1024u /* files one user has in flight at once */
#define ETOOMANYREFS (-109)

struct file;

struct unix_rights {
    struct unix_rights *next; /* the next message's, in a stream's queue */
    uint64_t at;              /* where in the stream its message begins */
    uint64_t end;             /* and where the piece of it sent with them ends */
    uint32_t count;
    uint32_t uid;             /* who they are charged to while in flight */
    struct file *file[];
};

/* The caller's descriptors `fds` as a record, each file held. NULL with
 * *err: KERR_INVAL for none or more than UNIX_RIGHTS_MAX, KERR_BADF for one
 * not open, ETOOMANYREFS over the user's limit, KERR_NOMEM. */
struct unix_rights *unix_rights_gather(const int32_t *fds, uint32_t count, int *err);

/* Every file of the record let go and the record freed; NULL is nothing. */
void unix_rights_drop(struct unix_rights *r);

/* The record's files made descriptors of the caller, their numbers into
 * `fds`: as many as `room` and the descriptor table allow, close-on-exec
 * when asked. The rest are let go and the record is freed. How many were
 * installed; *all says whether that was every one. */
uint32_t unix_rights_install(struct unix_rights *r, int32_t *fds, uint32_t room, bool cloexec, bool *all);

/* How many files are in flight, for every user together (/proc and tests). */
uint32_t unix_rights_in_flight(void);

#endif
