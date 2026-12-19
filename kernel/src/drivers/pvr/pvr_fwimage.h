/* pvr_fwimage — the GPU's firmware file, read and judged (plan C2.1, C4.1).
 *
 * Imagination's image is an ELF with a page behind it that says which core it
 * is for, where its sections go, and (before that page) what that core has and
 * needs: features, quirks, enhancements. Linux learns them there and has no
 * table of its own, and so does this driver. The checks are those of
 * pvr_fw_validate() in Linux 7.3.9 and those it leaves out: the file is taken
 * for hostile, and nothing in it makes this read outside it.
 *
 * Pure: host-tested, without the file, which is never in this repository. */
#ifndef MINIKERN_DRIVERS_PVR_FWIMAGE_H
#define MINIKERN_DRIVERS_PVR_FWIMAGE_H

#include <stdint.h>

#include "pvr_device.h" /* third_party/c/powervr: what a core has */
#include "pvr_fw_info.h"
#include "pvr_rogue_fwif_dev_info.h"

#define PVR_FWIMAGE_MAX_BYTES (4u << 20) /* this core's is 128 KiB */

struct pvr_fwimage {
    const uint8_t *data;
    uint32_t size;
    const struct pvr_fw_info_header *header;
    const struct pvr_fw_layout_entry *layout; /* header->layout_entry_num of them */
    uint32_t elf_bytes;                       /* what comes before the description */
    uint32_t code_bytes, data_bytes;          /* what the sections of each kind need */
};

/* Reads `size` bytes at `data` (8-byte aligned, and kept) as the image for the
 * core `bvnc` (16 bits each of b, v, n, c), and fills in `core`. KERR_INVAL
 * for anything else, with the reason in `*why`, a constant string. */
int pvr_fwimage_open(struct pvr_fwimage *img, const void *data, uint32_t size, uint64_t bvnc,
                     struct pvr_device *core, const char **why);

/* Writes the program into the two buffers, of code_bytes and data_bytes, each
 * segment where the section says that holds its address, and zeroes the rest
 * of them. KERR_INVAL, with the buffers half written, when the ELF is none for
 * a 32-bit MIPS, or a segment is in no section or not in the file. */
int pvr_fwimage_load(const struct pvr_fwimage *img, volatile uint8_t *code, volatile uint8_t *data);

/* The section with that id, or NULL. */
const struct pvr_fw_layout_entry *pvr_fwimage_section(const struct pvr_fwimage *img,
                                                      enum pvr_fw_section_id id);

#endif
