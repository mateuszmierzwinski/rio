/* futexop — what a `futex` operation word asks for (plan B2.2).
 *
 * One 32-bit word carries a command and two flags, and the commands read the
 * other arguments differently: FUTEX_WAIT's timeout is relative and always
 * measured on the monotonic clock's rate, FUTEX_WAIT_BITSET's is an absolute
 * time on the clock the flag names, and the requeues have no timeout at all
 * but a second count in its place. Decoding that in one pure function keeps
 * the system call to copying and waiting, and lets the rules be tested on
 * the host (futexop_test).
 *
 * The values are Linux's ABI. FUTEX_PRIVATE is accepted and changes nothing:
 * every futex here is keyed by its address space already.
 */
#ifndef MINIKERN_CORE_FUTEXOP_H
#define MINIKERN_CORE_FUTEXOP_H

#include <stdbool.h>
#include <stdint.h>

#define FUTEX_CMD_WAIT 0u
#define FUTEX_CMD_WAKE 1u
#define FUTEX_CMD_REQUEUE 3u
#define FUTEX_CMD_CMP_REQUEUE 4u
#define FUTEX_CMD_WAIT_BITSET 9u
#define FUTEX_CMD_WAKE_BITSET 10u
#define FUTEX_FLAG_PRIVATE 128u
#define FUTEX_FLAG_REALTIME 256u
#define FUTEX_BITSET_ANY 0xffffffffu

enum futex_kind { FUTEX_DO_WAIT, FUTEX_DO_WAKE, FUTEX_DO_REQUEUE };

struct futex_request {
    enum futex_kind kind;
    bool absolute; /* a wait's timeout is a time, not a duration */
    bool realtime; /* ... on the wall clock rather than the monotonic one */
    bool compare;  /* a requeue checks the word first */
    uint32_t bits; /* which waiters a wake reaches; a wait's own bits */
    /* Without FUTEX_PRIVATE: a word other processes may wait on too. It
     * changes the key only where the word lies in a shared area's mapping
     * (plan X1.4); everywhere else every futex is its address space's. */
    bool shared;
};

/* Decodes op, with bits the sixth argument (used by the bitset commands
 * only). KERR_OK with *r filled; KERR_INVAL for an empty bitset; KERR_NOSYS
 * for a command this kernel does not have (the priority-inheritance ones)
 * or the realtime flag on a command that takes no clock, as Linux answers. */
int futex_decode(uint32_t op, uint32_t bits, struct futex_request *r);

/* Whether a requeue's two counts are ones Linux accepts (not negative). */
bool futex_counts_valid(uint32_t wake, uint32_t move);

/* Whether addr can hold a futex word: four-byte aligned, not 0. */
bool futex_address_valid(uint64_t addr);

#endif
