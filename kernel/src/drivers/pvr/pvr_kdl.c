/* pvr_kdl — see pvr_kdl.h. */
#include "drivers/pvr/pvr_kdl.h"

#include <stddef.h>

#include "core/kdl_cmd.h"
#include "core/kdl_io.h"
#include "drivers/pvr/pvr_dump.h"
#include "drivers/pvr/pvr_gpu.h"
#include "drivers/pvr/pvr_power.h"
#include "lib/kfmt.h"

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

static int cmd_info(int argc, char **argv, void *ctx) {
    const struct pvr_gpu *g = pvr_gpu();
    char line[128];
    (void)argc;
    (void)argv;
    (void)ctx;
    if (!g->up) {
        kdl_io_puts("error=the-gpu-is-off\n");
        return 1;
    }
    (void)kfmt_snprintf(line, sizeof line, "gpu core=%u.%u.%u.%u core_hz=%llu\n", PVR_BVNC_PART(g->bvnc, 0),
                        PVR_BVNC_PART(g->bvnc, 1), PVR_BVNC_PART(g->bvnc, 2), PVR_BVNC_PART(g->bvnc, 3),
                        (unsigned long long)pvr_core_hz());
    kdl_io_puts(line);
    say_the_firmware(&g->firmware);
    say_the_facts(&g->core);
    return 0;
}

void pvr_kdl_install(void) {
    (void)kdl_add_command("pvr_info", "the GPU: which, its firmware, what it has", cmd_info, NULL);
}
