/* pvr_kdl — see pvr_kdl.h. */
#include "drivers/pvr/pvr_kdl.h"

#include <stddef.h>

#include "core/kdl_cmd.h"
#include "core/kdl_io.h"
#include "drivers/pvr/pvr_dump.h"
#include "drivers/pvr/pvr_fwtrace.h"
#include "drivers/pvr/pvr_gpu.h"
#include "drivers/pvr/pvr_power.h"
#include "drivers/pvr/pvr_regs.h"
#include "lib/kfmt.h"

static int off(void) {
    kdl_io_puts("error=the-gpu-is-off\n");
    return 1;
}

static void say_the_firmware(const struct pvr_fwimage *f) {
    char line[160];
    (void)kfmt_snprintf(line, sizeof line, "firmware version=%u.%u build=%u bytes=%u code=%u data=%u\n",
                        f->header->fw_version_major, f->header->fw_version_minor,
                        f->header->fw_version_build, f->size, f->code_bytes, f->data_bytes);
    kdl_io_puts(line);
    for (uint32_t i = 0; i < f->header->layout_entry_num; i++) {
        const struct pvr_fw_layout_entry *e = &f->layout[i];
        (void)kfmt_snprintf(line, sizeof line,
                            "section id=%u type=%s at=0x%x max=0x%x bytes=0x%x offset=0x%x\n", e->id,
                            e->type == FW_CODE ? "code" : "data", e->base_addr, e->max_size,
                            e->alloc_size, e->alloc_offset);
        kdl_io_puts(line);
    }
}

static void say_the_facts(const struct pvr_device *core) {
    struct pvr_fact f;
    char line[128];
    for (uint32_t i = 0; pvr_dump_fact(core, i, &f); i++) {
        if (f.here) {
            (void)kfmt_snprintf(line, sizeof line, f.counts ? "%s name=%s value=%llu\n" : "%s name=%s\n",
                                f.kind, f.name, (unsigned long long)f.value);
            kdl_io_puts(line);
        }
    }
}

static void say_the_state(const struct pvr_gpu *g) {
    char line[200];
    (void)kfmt_snprintf(line, sizeof line,
                        "state asleep=%u sent=%llu waiting=%u interrupts=%llu missed=%llu from_firmware=%llu "
                        "resets=%u sleeps=%u stalls=%u\n",
                        g->asleep ? 1u : 0u, (unsigned long long)g->cmd.sent, pvr_ccb_waiting(&g->fw.to),
                        (unsigned long long)g->cmd.interrupts, (unsigned long long)g->cmd.missed,
                        (unsigned long long)g->cmd.from_firmware, g->resets, g->sleeps, g->stalls);
    kdl_io_puts(line);
    for (uint32_t p = 0; p < PVR_FW_PARTS; p++) {
        const struct pvr_fw_object *o = &g->fw.part[p];
        (void)kfmt_snprintf(line, sizeof line, "part name=%s at=0x%x bytes=%llu phys=0x%llx cpu=0x%llx\n",
                            pvr_fw_part_name((enum pvr_fw_part)p), o->address, (unsigned long long)o->mem.bytes,
                            (unsigned long long)dma_address(&o->mem, 0),
                            (unsigned long long)(uintptr_t)o->mem.cpu);
        kdl_io_puts(line);
    }
}

static int cmd_info(int argc, char **argv, void *ctx) {
    const struct pvr_gpu *g = pvr_gpu();
    char line[128];
    (void)argc;
    (void)argv;
    (void)ctx;
    if (!g->up) {
        return off();
    }
    (void)kfmt_snprintf(line, sizeof line, "gpu core=%u.%u.%u.%u core_hz=%llu\n", PVR_BVNC_PART(g->bvnc, 0),
                        PVR_BVNC_PART(g->bvnc, 1), PVR_BVNC_PART(g->bvnc, 2), PVR_BVNC_PART(g->bvnc, 3),
                        (unsigned long long)pvr_core_hz());
    kdl_io_puts(line);
    say_the_state(g);
    say_the_firmware(&g->firmware);
    say_the_facts(&g->core);
    return 0;
}

/* The number in argv[1], or `otherwise`. */
static uint32_t number_or(int argc, char **argv, uint32_t otherwise) {
    uint32_t n = 0;
    for (const char *s = argc == 2 ? argv[1] : ""; *s >= '0' && *s <= '9'; s++) {
        n = n * 10u + (uint32_t)(*s - '0');
    }
    return n == 0 ? otherwise : n;
}

/* The last lines of the record: KDL's are records, so as `access text=`. */
static int cmd_regs(int argc, char **argv, void *ctx) {
    uint32_t want = number_or(argc, argv, 20), n = 0;
    char line[PVR_FWTRACE_LINE];
    (void)ctx;
    while (pvr_regs_line(n, line, sizeof line) != 0) {
        n++;
    }
    for (uint32_t i = n > want ? n - want : 0; i < n; i++) {
        (void)pvr_regs_line(i, line, sizeof line);
        kdl_io_puts("access text=");
        kdl_io_puts(line);
    }
    return 0;
}

static void open_the_log(struct pvr_fwtrace *t) {
    const volatile struct rogue_fwif_tracebuf *c = pvr_fw_cpu(&pvr_gpu()->fw, PVR_FW_TRACE_CTL);
    pvr_fwtrace_open(t, pvr_fw_cpu(&pvr_gpu()->fw, PVR_FW_TRACE0), c->tracebuf[0].trace_pointer);
}

/* The last entries of the firmware's log, and where it stopped itself. */
static int cmd_fwtrace(int argc, char **argv, void *ctx) {
    const volatile struct rogue_fwif_tracebuf *c;
    uint32_t want = number_or(argc, argv, 40), n = 0;
    struct pvr_fwtrace t;
    char line[PVR_FWTRACE_LINE];
    (void)ctx;
    if (!pvr_gpu()->up) {
        return off();
    }
    open_the_log(&t);
    while (pvr_fwtrace_next(&t, line, sizeof line) != 0) {
        n++;
    }
    open_the_log(&t);
    for (uint32_t i = 0; i < n && pvr_fwtrace_next(&t, line, sizeof line) != 0; i++) {
        if (i + want >= n) {
            kdl_io_puts("fw text=");
            kdl_io_puts(line);
        }
    }
    c = pvr_fw_cpu(&pvr_gpu()->fw, PVR_FW_TRACE_CTL);
    if (pvr_fwtrace_assert(&c->tracebuf[0], line, sizeof line)) {
        kdl_io_puts("fw text=");
        kdl_io_puts(line);
    }
    return 0;
}

/* Every slot that was ever used, with its first words. */
static void say_a_ring(const struct pvr_ccb *r, const volatile uint32_t *answers) {
    uint32_t next = pvr_ccb_next(r), waiting = pvr_ccb_waiting(r);
    char line[160];
    (void)kfmt_snprintf(line, sizeof line, "ring slots=%u next=%u waiting=%u\n", r->count, next, waiting);
    kdl_io_puts(line);
    for (uint32_t i = 0; i < r->count; i++) {
        const volatile uint32_t *c = r->commands + i * r->words;
        if (c[0] != 0) {
            (void)kfmt_snprintf(line, sizeof line,
                                "command slot=%u taken=%u answer=0x%x type=0x%x flags=0x%x data=%08x.%08x.%08x.%08x\n",
                                i, ((next - 1u - i) & (r->count - 1u)) >= waiting ? 1u : 0u,
                                answers == NULL ? 0 : answers[i], c[0], c[1], c[2], c[3], c[4], c[5]);
            kdl_io_puts(line);
        }
    }
}

static int cmd_kccb(int argc, char **argv, void *ctx) {
    (void)argc;
    (void)argv;
    (void)ctx;
    if (!pvr_gpu()->up) {
        return off();
    }
    say_a_ring(&pvr_gpu()->fw.to, pvr_fw_cpu(&pvr_gpu()->fw, PVR_FW_KCCB_ANSWERS));
    return 0;
}

static int cmd_fwccb(int argc, char **argv, void *ctx) {
    (void)argc;
    (void)argv;
    (void)ctx;
    if (!pvr_gpu()->up) {
        return off();
    }
    say_a_ring(&pvr_gpu()->fw.from, NULL);
    return 0;
}

void pvr_kdl_install(void) {
    (void)kdl_add_command("pvr_info", "the GPU: its state, its firmware, what it has", cmd_info, NULL);
    (void)kdl_add_command("pvr_regs", "pvr_regs [n]: its last register accesses", cmd_regs, NULL);
    (void)kdl_add_command("pvr_fwtrace", "pvr_fwtrace [n]: the last of its firmware's log", cmd_fwtrace, NULL);
    (void)kdl_add_command("pvr_kccb", "the commands to its firmware", cmd_kccb, NULL);
    (void)kdl_add_command("pvr_fwccb", "the commands from its firmware", cmd_fwccb, NULL);
}
