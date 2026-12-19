/* pvr_fwimage — see pvr_fwimage.h. */
#include "drivers/pvr/pvr_fwimage.h"

#include <stddef.h>

#include "core/errno.h"

#define MAJOR_MAX 1u /* the interface in third_party/c/powervr */
#define MASK_WORDS_MAX 64u
#define SECTION_BYTES_MAX (16u << 20)

static bool header_ok(const struct pvr_fw_info_header *h, uint64_t bvnc, const char **why) {
    if (h->info_version != PVR_FW_INFO_VERSION) {
        *why = "its description has another version";
    } else if (h->header_len != sizeof *h || h->layout_entry_size != sizeof(struct pvr_fw_layout_entry) ||
               h->layout_entry_num == 0 || h->layout_entry_num > PVR_FW_INFO_MAX_NUM_ENTRIES) {
        *why = "its description has another form";
    } else if ((h->flags & PVR_FW_FLAGS_OPEN_SOURCE) == 0 || h->fw_version_major == 0 ||
               h->fw_version_major > MAJOR_MAX) {
        *why = "its version is not one this driver speaks with";
    } else if (h->bvnc != bvnc) {
        *why = "it is for another core";
    } else if (h->fw_page_size != FW_BLOCK_SIZE) {
        *why = "its processor has another page size";
    } else {
        return true;
    }
    return false;
}

/* Each section fits what is set aside for it, and the sums stay small. */
static bool layout_ok(struct pvr_fwimage *img, const char **why) {
    *why = "its sections make no sense";
    for (uint32_t i = 0; i < img->header->layout_entry_num; i++) {
        const struct pvr_fw_layout_entry *e = &img->layout[i];
        uint32_t *sum = e->type == FW_CODE ? &img->code_bytes : &img->data_bytes;
        if (e->type != FW_CODE && e->type != FW_DATA) {
            return false; /* core memory: other processors than this core's have it */
        }
        if (e->alloc_size == 0 || e->alloc_size > SECTION_BYTES_MAX ||
            e->base_addr + e->alloc_size < e->base_addr || *sum > SECTION_BYTES_MAX) {
            return false;
        }
        *sum += e->alloc_size;
    }
    for (uint32_t i = 0; i < img->header->layout_entry_num; i++) {
        const struct pvr_fw_layout_entry *e = &img->layout[i];
        uint32_t room = e->type == FW_CODE ? img->code_bytes : img->data_bytes;
        if (e->alloc_offset > room || e->alloc_size > room - e->alloc_offset) {
            return false;
        }
    }
    return true;
}

/* Four counts, then that many 64-bit words of each. */
static bool core_ok(const struct pvr_fwimage *img, struct pvr_device *core, const char **why) {
    uint32_t bytes = img->header->device_info_size;
    const struct pvr_fw_device_info_header *h = (const void *)(img->data + img->elf_bytes);
    const u64 *words = (const u64 *)(h + 1);
    uint64_t total;
    *why = "what it says of the core does not fit";
    if (bytes < sizeof *h || h->brn_mask_size > MASK_WORDS_MAX || h->ern_mask_size > MASK_WORDS_MAX ||
        h->feature_mask_size > MASK_WORDS_MAX || h->feature_param_size > FW_BLOCK_SIZE) {
        return false;
    }
    total = h->brn_mask_size + h->ern_mask_size + h->feature_mask_size + h->feature_param_size;
    if (total > (bytes - sizeof *h) / sizeof(u64) || h->brn_mask_size == 0 || h->ern_mask_size == 0 ||
        h->feature_mask_size == 0) {
        return false;
    }
    pvr_device_info_set_quirks(core, words, (u32)h->brn_mask_size);
    words += h->brn_mask_size;
    pvr_device_info_set_enhancements(core, words, (u32)h->ern_mask_size);
    words += h->ern_mask_size;
    return pvr_device_info_set_features(core, words, (u32)h->feature_mask_size,
                                        (u32)h->feature_param_size) == 0;
}

int pvr_fwimage_open(struct pvr_fwimage *img, const void *data, uint32_t size, uint64_t bvnc,
                     struct pvr_device *core, const char **why) {
    *img = (struct pvr_fwimage){.data = data, .size = size};
    *core = (struct pvr_device){0};
    *why = "it is no firmware image";
    if (size < 2u * FW_BLOCK_SIZE || size > PVR_FWIMAGE_MAX_BYTES || size % FW_BLOCK_SIZE != 0 ||
        (uintptr_t)data % sizeof(u64) != 0) {
        return KERR_INVAL;
    }
    img->header = (const void *)(img->data + size - FW_BLOCK_SIZE);
    img->layout = (const void *)(img->header + 1);
    if (!header_ok(img->header, bvnc, why)) {
        return KERR_INVAL;
    }
    *why = "its description is longer than the file";
    if (img->header->device_info_size % sizeof(u64) != 0 ||
        img->header->device_info_size >= size - FW_BLOCK_SIZE) {
        return KERR_INVAL;
    }
    img->elf_bytes = size - FW_BLOCK_SIZE - img->header->device_info_size;
    if (!layout_ok(img, why) || !core_ok(img, core, why)) {
        return KERR_INVAL;
    }
    *why = "";
    return KERR_OK;
}

const struct pvr_fw_layout_entry *pvr_fwimage_section(const struct pvr_fwimage *img,
                                                      enum pvr_fw_section_id id) {
    for (uint32_t i = 0; i < img->header->layout_entry_num; i++) {
        if (img->layout[i].id == id) {
            return &img->layout[i];
        }
    }
    return NULL;
}
