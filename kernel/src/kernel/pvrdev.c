/* pvrdev — see pvrdev.h. */
#include "kernel/pvrdev.h"

#include <stddef.h>
#include <stdint.h>

#include "arch/riscv/plic.h"
#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/errno.h"
#include "drivers/pvr/pvr_fwtrace.h"
#include "drivers/pvr/pvr_gpu.h"
#include "drivers/pvr/pvr_kdl.h"
#include "drivers/pvr/pvr_power.h"
#include "drivers/pvr/pvr_regs.h"
#include "kernel/chardev.h"
#include "kernel/irqthread.h"
#include "kernel/kdl.h"
#include "kernel/mem.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"
#include "kernel/xfsmount.h"
#include "lib/kfmt.h"
#include "pvr_rogue_cr_defs.h"

#define FIRMWARE_DIRECTORY "/lib/firmware/" /* where Linux looks */
#define LOOK_EVERY_NS 500000000ull          /* as Linux's watchdog */
#define STATE_ROOM 256u

static struct fdt tree;

/* ── what the driver needs ──────────────────────────────────────────────── */

static int read_firmware(const char *name, uint8_t **data, uint32_t *size) {
    char path[96];
    (void)kfmt_snprintf(path, sizeof path, FIRMWARE_DIRECTORY "%s", name);
    return xfsmount_read_file(path, PVR_FWIMAGE_MAX_BYTES, data, size);
}

static void drop_firmware(uint8_t *data) {
    kfree(data);
}

static void sleep_until(uint64_t ns) {
    (void)sched_sleep_until(ns);
}

static void wake_all(const void *chan) {
    (void)sched_wake_on(chan, UINT32_MAX);
}

static bool is_ours(void *self) {
    (void)self;
    return pvr_gpu_irq_is_ours();
}

static void serve(void *self) {
    (void)self;
    pvr_gpu_irq();
}

/* The line is up before the driver listens, and would interrupt for ever: so
 * the source is let through only when it does. It is registered by the first
 * time that it does. */
static void let_interrupts(bool on) {
    static struct irqthread thread = {.name = "pvr_irq", .source = PVR_IRQ, .check = is_ours, .work = serve};
    static bool registered;
    if (!on) {
        plic_disable(PVR_IRQ);
    } else if (registered) {
        plic_enable(PVR_IRQ);
    } else {
        int rc = irqthread_register(&thread);
        registered = rc == KERR_OK;
        if (!registered) {
            kprintf("pvr: no interrupt (rc %d)\n", rc);
        }
    }
}

static struct pvr_ports ports = {.firmware = read_firmware,
                                 .drop = drop_firmware,
                                 .sleep_until = sleep_until,
                                 .cmd = {.wait = sched_wait_on, .wake = wake_all, .hold = sched_hold},
                                 .irq = let_interrupts};

static void watch(void *arg) {
    (void)arg;
    for (;;) {
        (void)sched_sleep_until(timer_ns() + LOOK_EVERY_NS);
        pvr_gpu_look_after();
    }
}

/* ── the words ──────────────────────────────────────────────────────────── */

static int word_on(const char *rest) {
    (void)rest;
    if (!pvr_gpu()->up) {
        pvr_regs_forget();
    }
    return pvr_gpu_start(&tree, &ports);
}

static int word_off(const char *rest) {
    (void)rest;
    return pvr_gpu_stop();
}

static int word_sleep(const char *rest) {
    (void)rest;
    return pvr_gpu_sleep();
}

static int word_wake(const char *rest) {
    (void)rest;
    return pvr_gpu_wake();
}

static int word_reset(const char *rest) {
    (void)rest;
    return pvr_gpu_reset("asked to");
}

static int word_ping(const char *rest) {
    uint64_t from = timer_ns();
    int rc = pvr_cmd_forget_tables(&pvr_gpu()->cmd);
    (void)rest;
    if (rc == KERR_OK) {
        kprintf("pvr: the firmware answers after %llu us\n", (unsigned long long)((timer_ns() - from) / 1000u));
    }
    return rc;
}

static int word_log(const char *rest) {
    uint32_t groups = 0;
    for (; (*rest >= '0' && *rest <= '9') || (*rest >= 'a' && *rest <= 'f'); rest++) {
        groups = groups * 16u + (uint32_t)(*rest <= '9' ? *rest - '0' : *rest - 'a' + 10);
    }
    return pvr_gpu()->cmd.open ? pvr_cmd_log(&pvr_gpu()->cmd, groups) : KERR_IO;
}

/* Its processor goes into reset, and nobody tells the driver. */
static int word_hang(const char *rest) {
    (void)rest;
    if (!pvr_gpu()->cmd.open) {
        return KERR_IO;
    }
    pvr_write64(ROGUE_CR_SOFT_RESET, ROGUE_CR_SOFT_RESET_GARTEN_EN);
    return KERR_OK;
}

/* Leaves what a firmware that stopped itself leaves, for the watcher to find. */
static int word_assert(const char *rest) {
    volatile struct rogue_fwif_tracebuf *t;
    (void)rest;
    if (!pvr_gpu()->cmd.open) {
        return KERR_IO;
    }
    t = pvr_fw_cpu(&pvr_gpu()->fw, PVR_FW_TRACE_CTL);
    t->tracebuf[0].assert_buf.line_num = 42;
    for (uint32_t i = 0; i < 4u; i++) {
        t->tracebuf[0].assert_buf.path[i] = "test"[i];
        t->tracebuf[0].assert_buf.info[i] = "0==1"[i];
    }
    return KERR_OK;
}

/* A command that there is not: the firmware passes over it without a word. */
static int word_confuse(const char *rest) {
    const struct rogue_fwif_kccb_cmd cmd = {
        .cmd_type = (enum rogue_fwif_kccb_cmd_type)(99u | ROGUE_CMD_MAGIC_DWORD_SHIFTED)};
    (void)rest;
    return pvr_cmd_run(&pvr_gpu()->cmd, &cmd, NULL);
}

static const struct {
    const char *word;
    int (*fn)(const char *rest);
} words[] = {{"0", word_off},     {"1", word_on},       {"sleep", word_sleep},    {"wake", word_wake},
             {"reset", word_reset}, {"ping", word_ping}, {"log", word_log},        {"hang", word_hang},
             {"confuse", word_confuse}, {"assert", word_assert}};

/* What follows the word, or NULL when the line begins with another. */
static const char *after_word(const char *line, const char *word) {
    while (*word != '\0' && *line == *word) {
        line++;
        word++;
    }
    if (*word != '\0' || (*line != '\0' && *line != '\n' && *line != ' ')) {
        return NULL;
    }
    return *line == ' ' ? line + 1 : line;
}

static int32_t gpu_write(struct file *f, const void *buf, uint32_t n) {
    char line[32] = {0};
    (void)f;
    if (n == 0 || n >= sizeof line) {
        return n == 0 ? 0 : KERR_INVAL;
    }
    if (uspace_copy_in(line, (virt_t)(uintptr_t)buf, n) != KERR_OK) {
        return KERR_FAULT;
    }
    for (uint32_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        const char *rest = after_word(line, words[i].word);
        if (rest != NULL) {
            int rc = words[i].fn(rest);
            return rc != KERR_OK ? rc : (int32_t)n;
        }
    }
    return KERR_INVAL;
}

/* ── reading ────────────────────────────────────────────────────────────── */

/* Gives whole lines as long as there is room for the longest. `next` writes
 * one into `line` and gives its length, 0 at the end. */
static int32_t read_lines(uint32_t (*next)(void *state, char *line), void *state, void *buf, uint32_t n) {
    char line[PVR_FWTRACE_LINE];
    uint32_t given = 0, len;
    if (n != 0 && n < sizeof line) {
        return KERR_INVAL;
    }
    while (n - given >= sizeof line && (len = next(state, line)) != 0) {
        if (uspace_copy_out((virt_t)(uintptr_t)buf + given, line, len) != KERR_OK) {
            return KERR_FAULT;
        }
        given += len;
    }
    return (int32_t)given;
}

static uint32_t state_line(char *out) {
    const struct pvr_gpu *g = pvr_gpu();
    return (uint32_t)kfmt_snprintf(
        out, STATE_ROOM,
        "# up=%u asleep=%u core=%u.%u.%u.%u core_hz=%llu lost=%u sent=%llu interrupts=%llu missed=%llu "
        "from_firmware=%llu resets=%u sleeps=%u\n",
        g->up ? 1u : 0u, g->asleep ? 1u : 0u, PVR_BVNC_PART(g->bvnc, 0), PVR_BVNC_PART(g->bvnc, 1),
        PVR_BVNC_PART(g->bvnc, 2), PVR_BVNC_PART(g->bvnc, 3), (unsigned long long)pvr_core_hz(), pvr_regs_lost(),
        (unsigned long long)g->cmd.sent, (unsigned long long)g->cmd.interrupts, (unsigned long long)g->cmd.missed,
        (unsigned long long)g->cmd.from_firmware, g->resets, g->sleeps);
}

/* `state`: which line comes next, 0 for the GPU's state. */
static uint32_t next_access(void *state, char *line) {
    uint32_t *at = state, n = (*at)++;
    return n == 0 ? state_line(line) : pvr_regs_line(n - 1u, line, PVR_FWTRACE_LINE);
}

static int32_t gpu_open(struct file *f) {
    f->priv = kzalloc(sizeof(uint32_t));
    return f->priv == NULL ? KERR_NOMEM : KERR_OK;
}

static void free_state(struct file *f) {
    kfree(f->priv);
}

static int32_t gpu_read(struct file *f, void *buf, uint32_t n) {
    return read_lines(next_access, f->priv, buf, n);
}

/* One open of the log: a copy, as the firmware goes on writing. */
struct log_open {
    struct pvr_fwtrace trace;
    uint32_t words[PVR_FWTRACE_WORDS];
};

static int32_t log_open(struct file *f) {
    const volatile struct rogue_fwif_tracebuf *t;
    const volatile uint32_t *from;
    struct log_open *o;
    if (!pvr_gpu()->up) {
        return KERR_NODEV;
    }
    o = kzalloc(sizeof *o);
    if (o == NULL) {
        return KERR_NOMEM;
    }
    t = pvr_fw_cpu(&pvr_gpu()->fw, PVR_FW_TRACE_CTL);
    from = pvr_fw_cpu(&pvr_gpu()->fw, PVR_FW_TRACE0);
    for (uint32_t i = 0; i < PVR_FWTRACE_WORDS; i++) {
        o->words[i] = from[i];
    }
    pvr_fwtrace_open(&o->trace, o->words, t->tracebuf[0].trace_pointer);
    f->priv = o;
    return KERR_OK;
}

static uint32_t next_entry(void *state, char *line) {
    return pvr_fwtrace_next(state, line, PVR_FWTRACE_LINE);
}

static int32_t log_read(struct file *f, void *buf, uint32_t n) {
    struct log_open *o = f->priv;
    return read_lines(next_entry, &o->trace, buf, n);
}

static const struct file_ops gpu_ops = {
    .open = gpu_open, .release = free_state, .read = gpu_read, .write = gpu_write};
static const struct file_ops log_ops = {.open = log_open, .release = free_state, .read = log_read};

static int make_node(const char *path, const struct file_ops *ops, uint32_t minor) {
    return chardev_register(&(struct chardev){.path = path,
                                              .ops = ops,
                                              .owner = {.mode = 0600u},
                                              .major = 240u, /* Linux's "local/experimental" */
                                              .minor = minor});
}

int pvrdev_install(const struct fdt *fdt, bool debug) {
    int rc = sched_start_kernel_thread("pvr_watch", watch, NULL, 0);
    tree = *fdt;
    ports.crashed = debug ? kdl_enter : NULL;
    pvr_kdl_install();
    rc = rc != KERR_OK ? rc : make_node("/dev/rio-gpu", &gpu_ops, 2);
    return rc != KERR_OK ? rc : make_node("/dev/rio-gpu-log", &log_ops, 3);
}
