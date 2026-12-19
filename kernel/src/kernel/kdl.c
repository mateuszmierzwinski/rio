/* kdl — see kdl.h. */
#include "kernel/kdl.h"

#include <stdbool.h>

#include "arch/riscv/sbi.h"
#include "arch/riscv/smp.h"
#include "arch/riscv/timer.h"
#include "arch/riscv/trap.h"
#include "core/errno.h"
#include "core/kdl_break.h"
#include "core/kdl_cmd.h"
#include "core/kdl_io.h"
#include "lib/kfmt.h"

#define NOBODY SMP_MAX_HARTS
#define PARK_WAIT_NS 1000000000ull
/* How often the wait for a key looks up to feed the watchdog. */
#define POLLS_A_WAIT 200000u

static struct {
    bool ready;
    struct kdl_break sequence;
    void (*while_waiting)(void);
    uint32_t owner; /* the hart at the prompt, NOBODY when there is none */
    bool parked[SMP_MAX_HARTS];
    uint64_t frames[SMP_MAX_HARTS]; /* where each parked hart stands, for `bt` */
    bool leaving;   /* `cont` was given */
    bool for_good;  /* entered on a panic */
    bool listening; /* a hart is reading the UART for the sequence */
} kdl = {.owner = NOBODY};

static uint32_t owner(void) {
    return __atomic_load_n(&kdl.owner, __ATOMIC_ACQUIRE);
}

/* ── the other harts ────────────────────────────────────────────────────── */

bool kdl_stop_here(void) {
    uint32_t me = smp_hart_index();
    if (owner() == NOBODY || owner() == me || me >= SMP_MAX_HARTS) {
        return false;
    }
    kdl.frames[me] = (uint64_t)(uintptr_t)__builtin_frame_address(0);
    __atomic_store_n(&kdl.parked[me], true, __ATOMIC_RELEASE);
    while (owner() != NOBODY) {
        __asm__ volatile("nop" : : : "memory");
    }
    __atomic_store_n(&kdl.parked[me], false, __ATOMIC_RELEASE);
    __asm__ volatile("fence.i" : : : "memory"); /* the debugger may have written code */
    return true;
}

static bool is_parked(uint32_t hart) {
    return __atomic_load_n(&kdl.parked[hart], __ATOMIC_ACQUIRE);
}

uint64_t kdl_frame_of(uint32_t hart) {
    return hart < SMP_MAX_HARTS && is_parked(hart) ? kdl.frames[hart] : 0;
}

/* The harts that run, this one aside, that have (not) parked. */
static uint64_t others(bool parked) {
    uint64_t mask = smp_running_mask(), found = 0;
    for (uint32_t i = 0; i < SMP_MAX_HARTS; i++) {
        bool counts = (mask >> i & 1u) != 0 && i != smp_hart_index();
        found |= counts && is_parked(i) == parked ? 1ull << i : 0u;
    }
    return found;
}

static void interrupt(uint64_t harts) {
    for (uint32_t i = 0; i < SMP_MAX_HARTS; i++) {
        if ((harts >> i & 1u) != 0) {
            (void)sbi_send_ipi(1ull, smp_hart(i)->id);
        }
    }
}

/* Waits for the other harts to park, or (parked false) to have left. Returns
 * the ones that did not in time. */
static uint64_t await_the_others(bool parked) {
    uint64_t began = timer_ns();
    while (others(!parked) != 0 && timer_ns() - began < PARK_WAIT_NS) {
    }
    return others(!parked);
}

/* ── the prompt ─────────────────────────────────────────────────────────── */

static void say(const char *key, uint64_t value) {
    char line[64];
    (void)kfmt_snprintf(line, sizeof line, "%s=%llx\n", key, (unsigned long long)value);
    kdl_io_puts(line);
}

/* One line, with the watchdog fed while nobody types: a reset in the middle
 * of a diagnosis would be the debugger's own doing. */
static void read_line(char *line, uint32_t room) {
    uint32_t n = 0;
    for (;;) {
        int c = -1;
        for (uint32_t i = 0; c < 0 && i < POLLS_A_WAIT; i++) {
            c = kdl_io_getc();
        }
        if (c < 0 && kdl.while_waiting != NULL) {
            kdl.while_waiting();
        }
        if (c == '\r' || c == '\n') {
            break;
        }
        if ((c == 0x08 || c == 0x7f) && n > 0) {
            n--;
            kdl_io_puts("\b \b");
        } else if (c >= 0x20 && c < 0x7f && n + 1u < room) {
            line[n++] = (char)c;
            (void)kdl_io_putc((char)c);
        }
    }
    line[n] = '\0';
    kdl_io_puts("\n");
}

static void prompt(void) {
    char line[KDL_LINE_MAX];
    kdl.leaving = false;
    while (!kdl.leaving) {
        kdl_io_puts("kdl> ");
        read_line(line, sizeof line);
        (void)kdl_run_line(line);
    }
}

/* Takes the debugger for this hart; false when another has it (and then this
 * one parks, as any hart does). A fault inside the debugger comes back here
 * on the hart that has it: said, and back to the prompt. */
static bool take(void) {
    uint32_t nobody = NOBODY, me = smp_hart_index();
    if (__atomic_compare_exchange_n(&kdl.owner, &nobody, me, false, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE)) {
        return true;
    }
    if (nobody != me) {
        (void)kdl_stop_here();
        return false;
    }
    kdl_io_puts("\nerror=fault-inside-kdl\n");
    return true;
}

static void (*went_on)(uint64_t now_ns);

void kdl_set_went_on(void (*fn)(uint64_t now_ns)) {
    went_on = fn;
}

static void enter(const char *reason) {
    uint64_t missing;
    if (!kdl.ready || !take()) {
        return;
    }
    interrupt(others(false));
    missing = await_the_others(true);
    kdl_io_puts("\n*** KDL: ");
    kdl_io_puts(reason);
    kdl_io_puts("\n");
    say("hart", smp_this_hart());
    say("harts_parked", others(true));
    if (missing != 0) {
        say("harts_not_answering", missing);
    }
    prompt();
    if (went_on != NULL) {
        went_on(timer_ns());
    }
    __atomic_store_n(&kdl.owner, NOBODY, __ATOMIC_RELEASE);
    missing = await_the_others(false);
    kdl_io_puts(missing == 0 ? "*** KDL: going on\n" : "*** KDL: going on; some harts have not\n");
}

void kdl_enter(const char *reason) {
    enter(reason);
}

void kdl_enter_panic(const struct trapframe *tf) {
    (void)tf; /* printed by the trap path; `bt` finds it on this stack */
    kdl.for_good = true;
    enter("panic");
}

/* ── the break-in ───────────────────────────────────────────────────────── */

void kdl_received(uint8_t byte) {
    if (kdl.ready && kdl_break_byte(&kdl.sequence, byte)) {
        enter("break-in");
    }
}

/* One hart at a time, **until its byte has been judged**: several wait at
 * once, and two that read a byte each would hand them over in either order. */
void kdl_listen(void) {
    bool complete;
    int c;
    if (!kdl.ready || owner() != NOBODY ||
        __atomic_exchange_n(&kdl.listening, true, __ATOMIC_ACQUIRE)) {
        return;
    }
    c = kdl_io_getc();
    complete = c >= 0 && kdl_break_byte(&kdl.sequence, (uint8_t)c);
    __atomic_store_n(&kdl.listening, false, __ATOMIC_RELEASE);
    if (complete) {
        enter("break-in");
    }
}

/* ── its own commands ───────────────────────────────────────────────────── */

static int cmd_cont(int argc, char **argv, void *ctx) {
    (void)argc;
    (void)argv;
    (void)ctx;
    if (kdl.for_good) {
        kdl_io_puts("error=entered-on-a-panic\n");
        return 1;
    }
    kdl.leaving = true;
    return 0;
}

static int cmd_reboot(int argc, char **argv, void *ctx) {
    (void)argc;
    (void)argv;
    (void)ctx;
    sbi_reboot();
    return 1; /* it came back: the firmware declined */
}

void kdl_init(const struct kdl_config *config) {
    kdl_io_init(config->uart);
    kdl_cmd_init();
    (void)kdl_add_command("cont", "leave the debugger; not after a panic", cmd_cont, NULL);
    (void)kdl_add_command("reboot", "reset the machine", cmd_reboot, NULL);
    kdl_break_default(&kdl.sequence);
    if (config->break_option != NULL) {
        (void)kdl_break_configure(&kdl.sequence, config->break_option, config->break_length);
    }
    kdl.while_waiting = config->while_waiting;
    kdl.ready = kdl.sequence.length != 0;
}
