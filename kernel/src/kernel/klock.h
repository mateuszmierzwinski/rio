/* klock — one lock around the kernel.
 *
 * It preserves exactly the property the single-hart design relied on — one
 * hart inside the kernel at a time — on four harts, without auditing every
 * structure first. The parallelism this buys is in **user space**, which is
 * where a program spends its time: four harts running user code, serialised
 * only while they are in a syscall.
 *
 * The protocol, which is the whole of it:
 *
 *   - A hart takes the lock when it **enters** the kernel from user mode,
 *     and releases it when it returns there.
 *   - An idle hart holds it only while it looks for work.
 *   - A thread switch **hands the lock on**: ownership is a hart's, and a
 *     switch does not change harts, so the resuming thread legitimately
 *     holds what the suspending one held.
 *
 * Interrupts are off throughout the kernel (the hardware clears `sstatus.SIE`
 * on a trap), so there is no nesting to worry about — except on the one path
 * that enables them deliberately, an idle hart's `wfi`, which is why
 * `klock_enter` reports whether it actually took the lock rather than
 * assuming.
 *
 * Finer locks come only where measurement asks for them. A kernel lock is
 * the right first answer because it is the one that cannot be subtly wrong.
 */
#ifndef MINIKERN_KERNEL_KLOCK_H
#define MINIKERN_KERNEL_KLOCK_H

#include <stdbool.h>
#include <stdint.h>

/* Takes the lock unless this hart already holds it. Reports whether it was
 * taken, which is what the caller must pass back to `klock_exit`. */
bool klock_enter(void);

/* Releases it, if `took` says this call owns it. */
void klock_exit(bool took);

/* Whether this hart holds it, for an assertion on a path that must be
 * inside the kernel's critical section. */
bool klock_held(void);

/* The lock's internals, for a diagnostic: the next ticket, the one being
 * served, and who holds it. A lock whose two numbers have diverged is a
 * machine that will stop, and the numbers say which side lost count. */
void klock_state(uint32_t *next, uint32_t *serving, uint64_t *owner);

/* Releases the lock, waits for an interrupt with interrupts enabled, and
 * takes it again. The only place in the kernel where interrupts are on, and
 * the reason `klock_enter` has to be re-entrant-aware: the interrupt that
 * wakes the hart arrives while it does not hold the lock. */
void klock_idle_wait(void);

/* How often an idle hart took the lock back after its wait, and the cycles it waited for it. */
void klock_idle_retakes(uint64_t *times, uint64_t *cycles);

/* The lock taken back by a hart that waited idle without it, counted as `klock_idle_wait`'s is. */
void klock_retake_after_idle(void);

/* Times a hart won the lock while another hart was still recorded as its
 * owner. Anything but zero means the one lock this kernel relies on is not
 * exclusive, and every "the lock prevents that" argument is void. */
uint32_t klock_breaches(void);

/* **What the lock costs**, for the question its roadmap entry poses: is
 * anything actually blocked on it?
 *
 * `acquires` is how syscall-heavy the workload was, `waited` how many
 * acquisitions had to wait at all, and `cycles`/`worst` whether that
 * waiting mattered. The last pair is what decides: many short waits are a
 * busy kernel, a few long ones are a ceiling. */
void klock_contention(uint64_t *acquires, uint64_t *waited, uint64_t *cycles, uint64_t *worst);

/* How long the lock is *held*, which is why it is waited for. A hart cannot
 * wait longer than another held, so a worst wait of milliseconds is evidence
 * about a long critical section rather than about syscall throughput. */
void klock_held_times(uint64_t *total, uint64_t *worst);

/* Starts a second record of the longest hold, kept beside the one since
 * boot: called when the loaded program starts, so that what the program
 * waits behind is not hidden by the boot's own one-off holds. */
void klock_mark_program(void);
void klock_worst_since_mark(uint64_t *cycles, uint64_t *caller, uint64_t *tag);

/* The return address of whoever held the lock longest, to be resolved against
 * the image with `nm`. An address is a fact where "some critical section is
 * long" is a hypothesis. */
uint64_t klock_worst_caller(void);

/* **What this hart is doing while it holds the lock**, recorded for whichever
 * hold turns out to be the longest. Set by whoever knows — the trap path puts
 * the cause in, the syscall layer the number — because the return address
 * only ever says "a trap". */
/* A syscall's tag is its number plus this, so that it cannot be read as a
 * trap cause — those are small numbers too, and a tag that is ambiguous
 * between "an interrupt" and "`read`" names nothing. */
#define KLOCK_TAG_SYSCALL 0x1000u
/* A step inside a long path, set by the path itself, so a stuck holder's tag
 * says where in it the lock is held (`uspace_destroy`: 1..7). */
#define KLOCK_TAG_STEP 0x2000u

/* Steps of the file cache's and the filesystem's way to the device, so that
 * `/proc/klockphases` says which part of an `fsync` the time is in:
 * +0x210 pages handed to the filesystem, +0x220.. the checkpoint's parts
 * (the log written, the blocks written, the transactions let go, the log
 * closed: core/xfs's `xfs_set_step_hook`). */
#define KLOCK_TAG_FILE_STEP (KLOCK_TAG_STEP + 0x210u)
#define KLOCK_TAG_XFS_STEP (KLOCK_TAG_STEP + 0x220u)

void klock_tag(uint64_t what);

/* The stuck report's writer: a byte straight to the console hardware, taking
 * no lock (the board's UART); the firmware's console when none is given. */
void klock_set_raw_putc(void (*putc)(char));

/* One line on that console for a waiter of another lock that is stuck: `label`, then `count` numbers
 * in hex. Safe with interrupts off and any lock held; dropped when another hart is printing. */
void klock_raw_report(const char *label, const uint64_t *values, uint32_t count);

/* The lock-order check: `holds` answers whether this hart holds a lock that must be taken inside the
 * kernel lock (the scheduler's). A wait for the kernel lock begun while it does is counted
 * (`klock_order_breaches`) and said on the raw console. */
void klock_set_inner_lock_check(bool (*holds)(void));
uint32_t klock_order_breaches(void);

/* The debugger's two looks (kernel/kdl.h): `asked` by every hart that wants
 * the lock, before it waits and as it does; `stuck` again and again by one
 * that has waited KLOCK_STUCK_NS. `asked` says whether the hart stood still
 * for the debugger: so did the holder then, and that time is no wait. */
void klock_set_debugger(bool (*asked)(void), void (*stuck)(void));
/* What a hart may do while it waits, again and again: serve the interrupts
 * that need no lock (`trap_serve_lockless_while_waiting`), which would
 * otherwise wait as long as the lock is held — up to 44 ms on the board, and
 * a vsync every 16.7 ms (E2.6). */
void klock_set_waiting_hook(void (*hook)(void));

/* Who can say more about a holder than its tag: the scheduler, which fills
 * `out` with the holder hart's thread id, the address that thread resumed
 * into, its state, what it last waited on, and its process: pid in the low
 * 32 bits, bit 32 set if that process is a zombie. Called by the stuck report,
 * without the lock (it is the lock that is stuck), so the values are a
 * best-effort snapshot. */
void klock_set_holder_detail(void (*fill)(uint32_t hart_index, uint64_t out[5]));
/* This hart's tag, so a step can mark itself and put the caller's back. */
uint64_t klock_tag_now(void);

/* Lets every hart that waits for the lock have it once, then takes it back,
 * still the same call's: for a long piece of work whose state is consistent
 * at the point it is called, and that nobody else can change meanwhile. A
 * hold over a few ms delays every timed wake, and with them the display's
 * flips (plan K4). Nothing if this hart does not hold the lock. */
void klock_let_others_in(void);

/* The same, but only once this hold has lasted half a millisecond: for a
 * point passed many times in a long piece of work, each of which may already
 * wait and so already lets the lock go. The block cache's device port is one:
 * a filesystem operation that finds every block in memory never waited, and
 * held the lock for as long as it computed, 1.9 s for an `fsync` of a large
 * file with every other hart, the pointer and the keys behind it (plan K4.2). */
void klock_let_others_in_when_long(void);

/* The system call this hart's hold runs (~0: none): a path that lets the lock
 * go and takes it again in the middle of a call says so again with
 * `klock_tag(KLOCK_TAG_SYSCALL + it)`, so the second hold is the call's too. */
uint64_t klock_hold_syscall_now(void);

/* One place the lock is held from: the caller of `klock_enter`, what the hold
 * was for (the system call it ran, as KLOCK_TAG_SYSCALL + its number, else its
 * first tag), how many holds, their cycles and the longest. */
struct klock_site {
    uint64_t caller, tag, count, cycles, max_cycles;
};

/* Counts holds by site from now on (`minikern.klocksites`); off, nothing is
 * counted and `/proc/klocksites` is empty. */
void klock_count_sites(bool on);

/* **Who asked for a wait, in a long hold's trail**: called at the top of the
 * scheduler's waiting entries with their caller's address, so that a hold
 * that ends in a sleep says whose sleep it was. Nothing while sites are not
 * counted. */
void klock_note_waiter(uint64_t caller);

/* Starts the count again, the long holds too (under the lock): `echo 0 >
 * /proc/klocksites`. */
void klock_forget_sites(void);

/* A hold over 5 ms, with the tags it passed (oldest first). */
#define KLOCK_LONG_TAGS 8u
struct klock_long {
    uint64_t caller, syscall, cycles, tags;
    uint64_t tag[KLOCK_LONG_TAGS];
    uint64_t at[KLOCK_LONG_TAGS]; /* cycles into the hold that each tag was set */
};

/* The i-th latest such hold (0: the latest); false past them. Kept with the
 * sites, under `minikern.klocksites`. */
bool klock_long_hold(uint32_t i, struct klock_long *out);

/* Time inside holds by the tag the holder was in (0: before its first):
 * how often the phase was entered and the cycles spent in it. */
struct klock_phase {
    uint64_t tag, count, cycles;
};

/* The i-th phase seen since the count began; false past the last. */
bool klock_phase(uint32_t i, struct klock_phase *out);

/* The i-th site seen since boot; false past the last. */
bool klock_site(uint32_t i, struct klock_site *out);
uint64_t klock_worst_tag(void);
/* The syscall number the longest hold belonged to, ~0 for a trap that was not
 * one (see `note_the_syscall`). */
uint64_t klock_worst_syscall(void);
/* The worst hold's last tags, oldest first, into `out`; returns how many. */
uint32_t klock_worst_trail(uint64_t out[], uint32_t cap);

/* A lock taken right after this one and given right before it, at every
 * take and give (plan K4.3, step 4b: the address spaces' locks). */
void klock_set_companion(void (*take)(void), void (*give)(void));

#endif
