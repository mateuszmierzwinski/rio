/* pollwait — who is asleep in `poll`, `select` or `epoll_pwait`, and for
 * which files (plan K8.1).
 *
 * Every waiter slept on one key, and every readiness change anywhere woke
 * them all: each then looked at everything it watches, with the kernel lock
 * held, found nothing and slept again. With Firefox's thirty pollers that
 * was most of 26,000 thread switches a second.
 *
 * A waiter now sleeps on a record of its own. While it looks at what it
 * watches (the look before it sleeps), each file it meets is put in the
 * record's filter: 256 bits, a file's address hashed to one. A change of a
 * file wakes the waiters whose filter has its bit. **The filter errs one
 * way only:** two files may share a bit, which wakes a waiter for nothing;
 * a file a waiter looked at is never missing from it. A file inside an epoll
 * instance inside another is met in the same look, so nesting needs nothing.
 *
 * A change that names no file (`file_readiness_changed(NULL)`: the console, a
 * fence) wakes every waiter. A waiter with no free record sleeps on the old
 * key, as does anything that waits for a file without these calls (a
 * blocking `read`): the key is still woken at every change.
 *
 * `minikern.wakeallpollers` is the control: every change wakes every waiter. */
#ifndef MINIKERN_KERNEL_POLLWAIT_H
#define MINIKERN_KERNEL_POLLWAIT_H

#include <stdbool.h>
#include <stdint.h>

struct file;
struct pollwaiter;

/* A record for the running thread, its filter empty; NULL when none is
 * free (the caller sleeps on the old key). */
struct pollwaiter *pollwait_begin(void);

/* From now, files met by `pollwait_met` go into w's filter, until
 * `pollwait_looked`. One look at a time is collected: a second waiter's look
 * begun before the first ended (a look that slept) leaves the first's
 * filter incomplete, which `pollwait_looked` says. */
void pollwait_look(struct pollwaiter *w);

/* The look is over: false when the filter may lack a file (the waiter is
 * then woken by every change). */
bool pollwait_looked(struct pollwaiter *w);

/* A file whose readiness the look in progress asked about. */
void pollwait_met(const struct file *f);

/* Sleeps until a file in w's filter changes, a signal comes or
 * `deadline_ns`. */
void pollwait_sleep(struct pollwaiter *w, uint64_t deadline_ns);

/* Gives the record back. */
void pollwait_end(struct pollwaiter *w);

/* f's readiness changed (NULL: something's did): wakes who watches it. */
void pollwait_changed(const struct file *f);

/* Every change wakes every waiter (the control). */
void pollwait_wake_everyone(bool on);

/* Waiters woken, and of those how many were woken though every change wakes
 * them (no filter, or the control): `/proc/klock`. */
void pollwait_counts(uint64_t *woken, uint64_t *unfiltered, uint64_t *changes);

#endif
