/* pvr_fw — see pvr_fw.h. */
#include "drivers/pvr/pvr_fw.h"
#include "drivers/pvr/pvr_power.h"

#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/klog.h"
#include "core/errno.h"
#include "pvr_rogue_heap_config.h"
#include "pvr_rogue_mips.h"

#define BOOT_LIMIT_NS 5000000000ull /* Linux's; it takes 0.2 ms there */
#define BOOT_SPIN_NS 2000000ull     /* so watch that long before sleeping */
#define BOOT_STEP_NS 1000000ull
#define NO_PLACE 0u /* wherever it fits; page 0 is the code's, which is said */
#define SLC_KIB_FOR_OVERLAP 4u

static const struct {
    const char *name;
    uint32_t bytes; /* 0: the image says */
    uint32_t page;  /* where it must be, or NO_PLACE */
} parts[PVR_FW_PARTS] = {
    [PVR_FW_CODE] = {"pvr_code", 0, 0},
    [PVR_FW_DATA] = {"pvr_data", 0, 0},
    [PVR_FW_CONNECTION] = {"pvr_connection", sizeof(struct rogue_fwif_connection_ctl), PVR_FWHEAP_CONNECTION_PAGE},
    [PVR_FW_KCCB_CTL] = {"pvr_kccb_ctl", sizeof(struct rogue_fwif_ccb_ctl), NO_PLACE},
    [PVR_FW_KCCB] = {"pvr_kccb", PVR_KCCB_COMMANDS * sizeof(struct rogue_fwif_kccb_cmd), NO_PLACE},
    [PVR_FW_FWCCB_CTL] = {"pvr_fwccb_ctl", sizeof(struct rogue_fwif_ccb_ctl), NO_PLACE},
    [PVR_FW_FWCCB] = {"pvr_fwccb", PVR_FWCCB_COMMANDS * sizeof(struct rogue_fwif_fwccb_cmd), NO_PLACE},
    [PVR_FW_KCCB_ANSWERS] = {"pvr_kccb_answers", PVR_KCCB_COMMANDS * sizeof(uint32_t), NO_PLACE},
    [PVR_FW_POWER_SYNC] = {"pvr_power_sync", sizeof(uint32_t), NO_PLACE},
    [PVR_FW_HWRINFO] = {"pvr_hwrinfo", sizeof(struct rogue_fwif_hwrinfobuf), NO_PLACE},
    [PVR_FW_MMUCACHE_SYNC] = {"pvr_mmucache_sync", sizeof(uint32_t), NO_PLACE},
    [PVR_FW_SYSDATA] = {"pvr_sysdata", sizeof(struct rogue_fwif_sysdata), NO_PLACE},
    [PVR_FW_FAULT_PAGE] = {"pvr_fault_page", AREA_PAGE, NO_PLACE},
    [PVR_FW_GPU_UTIL] = {"pvr_gpu_util", sizeof(struct rogue_fwif_gpu_util_fwcb), NO_PLACE},
    [PVR_FW_RUNTIME_CFG] = {"pvr_runtime_cfg", sizeof(struct rogue_fwif_runtime_cfg), NO_PLACE},
    [PVR_FW_TRACE0] = {"pvr_trace0", ROGUE_FW_TRACE_BUF_DEFAULT_SIZE_IN_DWORDS * 4u, NO_PLACE},
    [PVR_FW_TRACE1] = {"pvr_trace1", ROGUE_FW_TRACE_BUF_DEFAULT_SIZE_IN_DWORDS * 4u, NO_PLACE},
    [PVR_FW_TRACE_CTL] = {"pvr_trace_ctl", sizeof(struct rogue_fwif_tracebuf), NO_PLACE},
    [PVR_FW_OSDATA] = {"pvr_osdata", sizeof(struct rogue_fwif_osdata), NO_PLACE},
    [PVR_FW_OSINIT] = {"pvr_osinit", sizeof(struct rogue_fwif_osinit), PVR_FWHEAP_OSINIT_PAGE},
    [PVR_FW_SYSINIT] = {"pvr_sysinit", sizeof(struct rogue_fwif_sysinit), PVR_FWHEAP_SYSINIT_PAGE},
};

const char *pvr_fw_part_name(enum pvr_fw_part p) {
    return parts[p].name;
}

/* ── memory ─────────────────────────────────────────────────────────────── */

/* Gives a place in the heap to what is allocated. */
static void enter(struct pvr_fw *fw, struct pvr_fw_object *o, uint32_t page) {
    for (uint32_t i = 0; i < o->mem.bytes / AREA_PAGE; i++) {
        pvr_fwheap_enter(&fw->heap, page + i, dma_address(&o->mem, (uint64_t)i * AREA_PAGE));
    }
    o->page = page;
    o->address = PVR_FWHEAP_BASE + page * AREA_PAGE;
}

/* `fixed`: at *page, and not wherever it fits. */
static int make(struct pvr_fw *fw, const char *name, uint32_t bytes, bool fixed, uint32_t page,
                struct pvr_fw_object *out) {
    const struct dma_request want = {.name = name, .bytes = bytes};
    uint32_t pages;
    int rc = dma_alloc(&want, &out->mem);
    if (rc != KERR_OK) {
        return rc;
    }
    pages = (uint32_t)(out->mem.bytes / AREA_PAGE);
    rc = fixed ? pvr_fwheap_take_at(&fw->heap, page, pages) : pvr_fwheap_take(&fw->heap, pages, &page);
    if (rc != KERR_OK) {
        dma_free(&out->mem);
        return rc;
    }
    enter(fw, out, page);
    return KERR_OK;
}

int pvr_fw_object_make(struct pvr_fw *fw, const char *name, uint32_t bytes, struct pvr_fw_object *out) {
    int rc = make(fw, name, bytes, false, 0, out);
    if (rc != KERR_OK) {
        return rc;
    }
    if (out->fill != NULL) {
        out->fill(out->mem.cpu, out->self);
    }
    dma_publish();
    out->next = fw->objects;
    fw->objects = out;
    return KERR_OK;
}

void pvr_fw_object_free(struct pvr_fw *fw, struct pvr_fw_object *o) {
    struct pvr_fw_object **link = &fw->objects;
    while (*link != NULL && *link != o) {
        link = &(*link)->next;
    }
    if (*link != NULL) {
        *link = o->next;
    }
    if (o->address != 0) {
        pvr_fwheap_give(&fw->heap, o->page, (uint32_t)(o->mem.bytes / AREA_PAGE));
    }
    dma_free(&o->mem);
    *o = (struct pvr_fw_object){0};
}

static int make_part(struct pvr_fw *fw, const struct pvr_fw_machine *m, enum pvr_fw_part p) {
    const struct pvr_fw_layout_entry *data = pvr_fwimage_section(m->image, MIPS_PRIVATE_DATA);
    uint32_t bytes = parts[p].bytes, page = parts[p].page;
    if (p == PVR_FW_CODE) {
        bytes = m->image->code_bytes;
    } else if (p == PVR_FW_DATA) {
        bytes = m->image->data_bytes;
        page = data == NULL ? PVR_FWHEAP_PAGES : data->base_addr % (PVR_FWHEAP_PAGES * AREA_PAGE) / AREA_PAGE;
    }
    return make(fw, parts[p].name, bytes, p == PVR_FW_CODE || page != NO_PLACE, page, &fw->part[p]);
}

void pvr_fw_free(struct pvr_fw *fw) {
    for (uint32_t p = 0; p < PVR_FW_PARTS; p++) {
        pvr_fw_object_free(fw, &fw->part[p]);
    }
    dma_free(&fw->table);
}

static int make_all(struct pvr_fw *fw, const struct pvr_fw_machine *m) {
    const struct dma_request table = {.name = "pvr_mips_table", .bytes = PVR_FWHEAP_TABLE_BYTES};
    int rc = dma_alloc(&table, &fw->table);
    if (rc != KERR_OK) {
        return rc;
    }
    pvr_fwheap_init(&fw->heap, fw->table.cpu);
    for (uint32_t p = 0; rc == KERR_OK && p < PVR_FW_PARTS; p++) {
        rc = make_part(fw, m, (enum pvr_fw_part)p);
    }
    return rc;
}

/* ── what it is told ────────────────────────────────────────────────────── */

void *pvr_fw_cpu(const struct pvr_fw *fw, enum pvr_fw_part p) {
    return fw->part[p].mem.cpu;
}

static uint32_t address(const struct pvr_fw *fw, enum pvr_fw_part p) {
    return fw->part[p].address;
}

static void tell_the_rings(struct pvr_fw *fw) {
    pvr_ccb_init(&fw->to, pvr_fw_cpu(fw, PVR_FW_KCCB_CTL), pvr_fw_cpu(fw, PVR_FW_KCCB), PVR_KCCB_COMMANDS,
                 sizeof(struct rogue_fwif_kccb_cmd));
    pvr_ccb_init(&fw->from, pvr_fw_cpu(fw, PVR_FW_FWCCB_CTL), pvr_fw_cpu(fw, PVR_FW_FWCCB), PVR_FWCCB_COMMANDS,
                 sizeof(struct rogue_fwif_fwccb_cmd));
}

static void tell_the_trace(const struct pvr_fw *fw) {
    struct rogue_fwif_tracebuf *t = pvr_fw_cpu(fw, PVR_FW_TRACE_CTL);
    t->tracebuf_size_in_dwords = ROGUE_FW_TRACE_BUF_DEFAULT_SIZE_IN_DWORDS;
    t->log_type = fw->log_groups == 0 ? ROGUE_FWIF_LOG_TYPE_NONE : fw->log_groups | ROGUE_FWIF_LOG_TYPE_TRACE;
    t->tracebuf[0].trace_buffer_fw_addr = address(fw, PVR_FW_TRACE0);
    t->tracebuf[1].trace_buffer_fw_addr = address(fw, PVR_FW_TRACE1);
    /* Linux leaves its own pointers in `trace_buffer`; they are nobody's else. */
}

/* **For probing the firmware as a black box** (Matt, 2026-12-28: allowed; its licence forbids taking it
 * apart, and nothing here does): flags from the published interface (`pvr_rogue_fwif.h`, the
 * ROGUE_FWIF_INICFG_* and ROGUE_FWIF_INICFG_OS_* words) that the driver does not set by itself, given
 * at boot and told to the firmware as it starts, so that what it then does can be measured. The
 * system's flags are Linux's unless asked. */
static uint32_t probe_config;
/* **The firmware switches contexts**, for the transfer and the fragment work: without the flags
 * it finishes whatever it began before it looks at priorities, and the desktop's high-priority
 * frame waited behind a busy program's jobs. Linux leaves the word 0 (so `tools/linux/fw_diff.py`
 * shows this one word differing from the oracle); found by probing on 2026-12-28: gears flat out
 * in a window, the desktop 47.7 frames a second without and 58.0 with, gears 242 and 192; stills,
 * ladder and 519 Khronos cases the same, no reset.
 *
 * **Not for the geometry work** (2026-12-30). The flag for it was set too, and a geometry job set
 * aside half-way did not go on correctly: taken up again it read GPU address 0xd0, the firmware
 * ended it ("it hung the GPU"), the program lost the frame and now and then the GPU stood still
 * until the deadline. What stores and reloads a half-done geometry job is the program's own (Mesa's
 * context store and resume tasks), and since Linux never asks for this switch, Mesa's have not
 * been run anywhere: one frame of a game replayed in a window lost about 27 jobs in 2,000 frames
 * under a desktop at high priority. A geometry job is short (2.6 ms on average here, 139 ms the
 * longest measured), so a job of higher priority waits for it; a fragment job, which is the long
 * one, is still set aside. `minikern.pvroscfg=0` is Linux's way; 7 is all three, for working on
 * Mesa's tasks. */
static uint32_t probe_os_config = ROGUE_FWIF_INICFG_OS_CTXSWITCH_TDM_EN | ROGUE_FWIF_INICFG_OS_CTXSWITCH_FRAG_EN;

void pvr_fw_probe_flags(uint32_t config) {
    probe_config = config;
}

void pvr_fw_os_flags(uint32_t os_config) {
    probe_os_config = os_config;
}

static void tell_the_settings(const struct pvr_fw *fw, const struct pvr_fw_machine *m) {
    struct rogue_fwif_sysdata *sys = pvr_fw_cpu(fw, PVR_FW_SYSDATA);
    struct rogue_fwif_runtime_cfg *run = pvr_fw_cpu(fw, PVR_FW_RUNTIME_CFG);
    struct rogue_fwif_gpu_util_fwcb *util = pvr_fw_cpu(fw, PVR_FW_GPU_UTIL);
    struct rogue_fwif_osdata *os = pvr_fw_cpu(fw, PVR_FW_OSDATA);
    uint32_t *fault = pvr_fw_cpu(fw, PVR_FW_FAULT_PAGE);
    sys->config_flags = m->core->features.slc_size_in_kilobytes < SLC_KIB_FOR_OVERLAP
                            ? (u32)ROGUE_FWIF_INICFG_DISABLE_DM_OVERLAP
                            : 0;
    sys->config_flags |= probe_config;
    os->fw_os_config_flags = probe_os_config;
    run->core_clock_speed = m->core_hz;
    run->active_pm_latency_persistant = true;
    run->default_dusts_num_init = (u32)m->core->features.num_clusters;
    util->last_word = PVR_FWIF_GPU_UTIL_STATE_IDLE;
    os->power_sync_fw_addr = address(fw, PVR_FW_POWER_SYNC);
    for (uint32_t i = 0; i < AREA_PAGE / sizeof *fault; i++) {
        fault[i] = 0xdeadbee0u;
    }
}

static void tell_osinit(const struct pvr_fw *fw) {
    struct rogue_fwif_osinit *i = pvr_fw_cpu(fw, PVR_FW_OSINIT);
    i->kernel_ccbctl_fw_addr = address(fw, PVR_FW_KCCB_CTL);
    i->kernel_ccb_fw_addr = address(fw, PVR_FW_KCCB);
    i->kernel_ccb_rtn_slots_fw_addr = address(fw, PVR_FW_KCCB_ANSWERS);
    i->firmware_ccbctl_fw_addr = address(fw, PVR_FW_FWCCB_CTL);
    i->firmware_ccb_fw_addr = address(fw, PVR_FW_FWCCB);
    i->rogue_fwif_hwr_info_buf_ctl_fw_addr = address(fw, PVR_FW_HWRINFO);
    i->fw_os_data_fw_addr = address(fw, PVR_FW_OSDATA);
    rogue_fwif_compchecks_bvnc_init(&i->rogue_comp_checks.hw_bvnc);
    rogue_fwif_compchecks_bvnc_init(&i->rogue_comp_checks.fw_bvnc);
}

static void tell_sysinit(const struct pvr_fw *fw, const struct pvr_fw_machine *m) {
    struct rogue_fwif_sysinit *i = pvr_fw_cpu(fw, PVR_FW_SYSINIT);
    i->fault_phys_addr = dma_address(&fw->part[PVR_FW_FAULT_PAGE].mem, 0);
    i->pds_exec_base = ROGUE_PDSCODEDATA_HEAP_BASE;
    i->usc_exec_base = ROGUE_USCCODE_HEAP_BASE;
    i->runtime_cfg_fw_addr = address(fw, PVR_FW_RUNTIME_CFG);
    i->trace_buf_ctl_fw_addr = address(fw, PVR_FW_TRACE_CTL);
    i->fw_sys_data_fw_addr = address(fw, PVR_FW_SYSDATA);
    i->gpu_util_fw_cb_ctl_fw_addr = address(fw, PVR_FW_GPU_UTIL);
    i->firmware_perf = FW_PERF_CONF_NONE;
    i->initial_core_clock_speed = m->core_hz;
    i->gpio_validation_mode = ROGUE_FWIF_GPIO_VAL_OFF;
    i->marker_val = 1;
}

/* What the processor reads before it has page tables: physical addresses. */
static int tell_the_processor(struct pvr_fw *fw, const struct pvr_fw_machine *m) {
    const struct pvr_fw_layout_entry *boot = pvr_fwimage_section(m->image, MIPS_BOOT_CODE),
                                     *exceptions = pvr_fwimage_section(m->image, MIPS_EXCEPTIONS_CODE),
                                     *data = pvr_fwimage_section(m->image, MIPS_BOOT_DATA),
                                     *stack = pvr_fwimage_section(m->image, MIPS_STACK);
    struct rogue_mipsfw_boot_data *b;
    if (boot == NULL || exceptions == NULL || data == NULL || stack == NULL ||
        data->alloc_size < ROGUE_MIPSFW_BOOTLDR_CONF_OFFSET + sizeof *b) {
        return KERR_INVAL;
    }
    fw->places.boot_code = dma_address(&fw->part[PVR_FW_CODE].mem, boot->alloc_offset);
    fw->places.exceptions = dma_address(&fw->part[PVR_FW_CODE].mem, exceptions->alloc_offset);
    fw->places.boot_data = dma_address(&fw->part[PVR_FW_DATA].mem, data->alloc_offset);
    b = (void *)((uint8_t *)pvr_fw_cpu(fw, PVR_FW_DATA) + data->alloc_offset + ROGUE_MIPSFW_BOOTLDR_CONF_OFFSET);
    b->stack_phys_addr = dma_address(&fw->part[PVR_FW_DATA].mem, stack->alloc_offset);
    b->reg_base = m->registers;
    for (uint32_t i = 0; i < ROGUE_MIPSFW_MAX_NUM_PAGETABLE_PAGES; i++) {
        b->pt_phys_addr[i] = dma_address(&fw->table, (uint64_t)i * AREA_PAGE);
    }
    b->pt_log2_page_size = ROGUE_MIPSFW_LOG2_PAGE_SIZE_4K;
    b->pt_num_pages = ROGUE_MIPSFW_MAX_NUM_PAGETABLE_PAGES;
    return KERR_OK;
}

static int fill(struct pvr_fw *fw) {
    const struct pvr_fw_machine *m = &fw->machine;
    int rc = pvr_fwimage_load(m->image, pvr_fw_cpu(fw, PVR_FW_CODE), pvr_fw_cpu(fw, PVR_FW_DATA));
    rc = rc != KERR_OK ? rc : tell_the_processor(fw, m);
    if (rc != KERR_OK) {
        kprintf("pvr: the firmware's program makes no sense\n");
        return rc;
    }
    tell_the_rings(fw);
    tell_the_trace(fw);
    tell_the_settings(fw, m);
    tell_osinit(fw);
    tell_sysinit(fw, m);
    dma_publish();
    return KERR_OK;
}

/* ── the start ──────────────────────────────────────────────────────────── */

static int wait_until_it_runs(const struct pvr_fw *fw) {
    const volatile struct rogue_fwif_sysinit *i = pvr_fw_cpu(fw, PVR_FW_SYSINIT);
    uint64_t from = timer_ns(), now = from;
    while (!i->firmware_started && now - from < BOOT_LIMIT_NS) {
        if (now - from > BOOT_SPIN_NS) {
            fw->machine.sleep_until(now + BOOT_STEP_NS);
        }
        now = timer_ns();
    }
    if (!i->firmware_started) {
        kprintf("pvr: the firmware did not start within 5 s\n");
        return KERR_TIMEDOUT;
    }
    if (pvr_power_first()) {
        klog_kept("pvr: the firmware runs, after %llu us\n", (unsigned long long)((now - from) / 1000u));
    }
    return KERR_OK;
}

int pvr_fw_make(struct pvr_fw *fw, const struct pvr_fw_machine *m) {
    static const struct pvr_fw nothing; /* too much for the stack */
    uint32_t log_groups = fw->log_groups;
    int rc;
    *fw = nothing;
    fw->machine = *m;
    fw->log_groups = log_groups;
    rc = make_all(fw, m);
    rc = rc != KERR_OK ? rc : fill(fw);
    if (rc != KERR_OK) {
        kprintf("pvr: no firmware in memory (rc %d)\n", rc);
        pvr_fw_free(fw);
    }
    return rc;
}

static void wipe(const struct pvr_fw_object *o) {
    volatile uint64_t *at = o->mem.cpu;
    for (uint64_t i = 0; i < o->mem.bytes / sizeof *at; i++) {
        at[i] = 0;
    }
}

int pvr_fw_make_again(struct pvr_fw *fw) {
    for (uint32_t p = 0; p < PVR_FW_PARTS; p++) {
        if (p != PVR_FW_TRACE0 && p != PVR_FW_TRACE1) {
            wipe(&fw->part[p]);
        }
    }
    for (struct pvr_fw_object *o = fw->objects; o != NULL; o = o->next) {
        wipe(o);
        if (o->fill != NULL) {
            o->fill(o->mem.cpu, o->self);
        }
    }
    return fill(fw);
}

int pvr_fw_run(struct pvr_fw *fw) {
    volatile struct rogue_fwif_sysinit *i = pvr_fw_cpu(fw, PVR_FW_SYSINIT);
    int rc;
    i->firmware_started = false; /* what an earlier start left */
    dma_publish();
    rc = pvr_start(fw->machine.core, &fw->places);
    return rc != KERR_OK ? rc : wait_until_it_runs(fw);
}
