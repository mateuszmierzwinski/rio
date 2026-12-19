/* The GPU firmware's description (drivers/pvr/pvr_fwimage.h), on an image made
 * here: the real one may not be in this repository. `pvr_fwimage_test <file>`
 * reads a real one and prints what it says. */
#include "drivers/pvr/pvr_fwimage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/errno.h"
#include "drivers/pvr/pvr_dump.h"
#include "ktest.h"

#define CORE 0x00240032003600b6ull
#define PAGES 4u
#define SIZE (PAGES * 4096u)

static _Alignas(8) uint8_t file[SIZE];
static struct pvr_fw_info_header *const head = (void *)(file + SIZE - 4096u);
static struct pvr_fw_layout_entry *const layout = (void *)(file + SIZE - 4096u + sizeof *head);
static struct pvr_fw_device_info_header *const info = (void *)(file + SIZE - 8192u);
static u64 *const words = (void *)(file + SIZE - 8192u + sizeof *info);

static struct pvr_fwimage img;
static struct pvr_device core;
static const char *why;

/* A good image: one code and two data sections; quirk 0, enhancement 1, and
 * the features mips, num_clusters (2) and phys_bus_width (36). */
static void make(void) {
    memset(file, 0, sizeof file);
    *head = (struct pvr_fw_info_header){.info_version = 3, .header_len = sizeof *head,
                                        .layout_entry_num = 3, .layout_entry_size = sizeof *layout,
                                        .bvnc = CORE, .fw_page_size = 4096, .flags = 1,
                                        .fw_version_major = 1, .device_info_size = 4096};
    layout[0] = (struct pvr_fw_layout_entry){MIPS_CODE, FW_CODE, 0xc0000000u, 0x2000, 0x1000, 0};
    layout[1] = (struct pvr_fw_layout_entry){MIPS_PRIVATE_DATA, FW_DATA, 0xc0032000u, 0x2000, 0x2000, 0};
    layout[2] = (struct pvr_fw_layout_entry){MIPS_STACK, FW_DATA, 0xcf600000u, 0x1000, 0x1000, 0x2000};
    *info = (struct pvr_fw_device_info_header){1, 1, 2, 2};
    words[0] = BIT_ULL(PVR_FW_HAS_BRN_44079);
    words[1] = BIT_ULL(PVR_FW_HAS_ERN_38020);
    words[2] = BIT_ULL(PVR_FW_HAS_FEATURE_MIPS) | BIT_ULL(PVR_FW_HAS_FEATURE_NUM_CLUSTERS) |
               BIT_ULL(PVR_FW_HAS_FEATURE_PHYS_BUS_WIDTH);
    words[4] = 2;
    words[5] = 36;
}

static int open_it(void) {
    return pvr_fwimage_open(&img, file, SIZE, CORE, &core, &why);
}

static void test_a_good_image(void) {
    make();
    KTEST_CHECK(open_it() == KERR_OK && why[0] == '\0');
    KTEST_CHECK(img.elf_bytes == SIZE - 8192u && img.code_bytes == 0x1000u && img.data_bytes == 0x3000u);
    KTEST_CHECK(pvr_fwimage_section(&img, MIPS_STACK) == &img.layout[2]);
    KTEST_CHECK(pvr_fwimage_section(&img, MIPS_BOOT_CODE) == NULL);
    KTEST_CHECK(core.features.has_mips && core.features.has_num_clusters && !core.features.has_meta);
    KTEST_CHECK(core.features.num_clusters == 2 && core.features.phys_bus_width == 36);
    KTEST_CHECK(core.quirks.has_brn44079 && !core.quirks.has_brn47217);
    KTEST_CHECK(core.enhancements.has_ern38020 && !core.enhancements.has_ern35421 && core.unknown == 0);
}

static void refused(const char *reason) {
    KTEST_CHECK(open_it() == KERR_INVAL);
    KTEST_CHECK(strstr(why, reason) != NULL);
    make();
}

#define REFUSED(change, reason) \
    do {                        \
        make();                 \
        change;                 \
        refused(reason);        \
    } while (0)

static void test_bad_images(void) {
    REFUSED(head->info_version = 2, "version");
    REFUSED(head->header_len = 47, "form");
    REFUSED(head->layout_entry_num = 9, "form");
    REFUSED(head->layout_entry_num = 0, "form");
    REFUSED(head->layout_entry_size = 28, "form");
    REFUSED(head->flags = 0, "speaks");
    REFUSED(head->fw_version_major = 0, "speaks");
    REFUSED(head->fw_version_major = 2, "speaks");
    REFUSED(head->bvnc++, "another core");
    REFUSED(head->fw_page_size = 65536, "page size");
    REFUSED(head->device_info_size = SIZE, "longer");
    REFUSED(head->device_info_size = SIZE - 4096u, "longer");
    REFUSED(head->device_info_size = 0xfffffff8u, "longer");
    REFUSED(head->device_info_size = 4095, "longer");
    REFUSED(head->device_info_size = 24, "core");
    REFUSED(layout[1].alloc_size = 0, "sections");
    REFUSED(layout[1].alloc_size = 0xfffff000u, "sections");
    REFUSED(layout[1].base_addr = 0xfffff000u, "sections");
    REFUSED(layout[2].alloc_offset = 0x2001, "sections");
    REFUSED(layout[2].alloc_offset = 0xfffff000u, "sections");
    REFUSED(layout[0].type = FW_COREMEM_CODE, "sections");
    REFUSED(layout[0].type = NONE, "sections");
}

/* The counts of the core's description: each alone, their sum, and ones that
 * add up to little because they are huge. */
static void test_bad_counts(void) {
    REFUSED(info->brn_mask_size = 0, "core");
    REFUSED(info->ern_mask_size = 65, "core");
    REFUSED(info->feature_mask_size = ~0ull, "core");
    REFUSED(info->feature_param_size = 505, "core");
    REFUSED((info->brn_mask_size = ~0ull, info->ern_mask_size = 2), "core");
    REFUSED(info->feature_param_size = 1, "core"); /* two features have a value */
    make();
    info->feature_param_size = 504; /* exactly to the end */
    KTEST_CHECK(open_it() == KERR_OK);
}

static void test_sizes_and_unknown_bits(void) {
    static _Alignas(8) uint8_t small[8192];
    KTEST_CHECK(pvr_fwimage_open(&img, small, 0, CORE, &core, &why) == KERR_INVAL);
    KTEST_CHECK(pvr_fwimage_open(&img, small, 4096, CORE, &core, &why) == KERR_INVAL);
    KTEST_CHECK(pvr_fwimage_open(&img, small, 8191, CORE, &core, &why) == KERR_INVAL);
    make();
    KTEST_CHECK(pvr_fwimage_open(&img, file + 4, SIZE - 4096u, CORE, &core, &why) == KERR_INVAL);
    make();
    words[0] |= BIT_ULL(PVR_FW_HAS_BRN_MAX); /* one nobody here has heard of: said, and no harm */
    KTEST_CHECK(open_it() == KERR_OK && core.unknown == 1);
}

/* Each bit alone switches on exactly the fact of its place in the list. */
static void test_names(void) {
    struct pvr_fact f;
    uint32_t n = 0;
    while (pvr_dump_fact(&core, n, &f)) {
        n++;
    }
    KTEST_CHECK(n == (uint32_t)PVR_FW_HAS_FEATURE_MAX + PVR_FW_HAS_BRN_MAX + PVR_FW_HAS_ERN_MAX);
    for (uint32_t bit = 0; bit < PVR_FW_HAS_FEATURE_MAX; bit++) {
        make();
        words[0] = words[1] = words[3] = 0;
        words[2] = 0;
        words[2 + bit / 64u] = BIT_ULL(bit % 64u);
        words[4] = 77;
        KTEST_CHECK(open_it() == KERR_OK);
        for (uint32_t i = 0; pvr_dump_fact(&core, i, &f); i++) {
            KTEST_CHECK(f.here == (i == bit) && f.value == (i == bit && f.counts ? 77u : 0u));
        }
    }
    make();
    (void)open_it();
    KTEST_CHECK(pvr_dump_fact(&core, PVR_FW_HAS_FEATURE_MIPS, &f) && strcmp(f.name, "mips") == 0);
    KTEST_CHECK(pvr_dump_fact(&core, PVR_FW_HAS_FEATURE_MAX, &f) && strcmp(f.name, "brn44079") == 0 && f.here);
}

/* ── the program ── */

struct segment {
    uint32_t type, offset, vaddr, paddr, filesz, memsz, flags, align;
};

static uint8_t code[0x1000 + 16], data[0x3000 + 16];

static struct segment *make_elf(void) {
    static const uint8_t ident[] = {0x7f, 'E', 'L', 'F', 1, 1, 1};
    struct segment *s = (void *)(file + 52);
    make();
    memcpy(file, ident, sizeof ident);
    *(uint16_t *)(file + 18) = 8;  /* MIPS */
    *(uint32_t *)(file + 28) = 52; /* the segments */
    *(uint16_t *)(file + 42) = 32;
    *(uint16_t *)(file + 44) = 3;
    memset(file + 0x400, 0x11, 0x100);
    memset(file + 0x500, 0x22, 0x100);
    s[0] = (struct segment){1, 0x400, 0xc0000010u, 0, 0x100, 0x100, 0, 0};
    s[1] = (struct segment){1, 0x500, 0xcf600000u, 0, 0x80, 0x1000, 0, 0}; /* the third section */
    s[2] = (struct segment){6, 0xffffffffu, 0, 0, 0xffffffffu, 0, 0, 0};   /* not loaded: not looked at */
    (void)open_it();
    memset(code, 0xee, sizeof code);
    memset(data, 0xee, sizeof data);
    return s;
}

static int load_it(void) {
    return pvr_fwimage_load(&img, code, data);
}

static void test_loading(void) {
    uint32_t wrong = 0;
    (void)make_elf();
    KTEST_CHECK(load_it() == KERR_OK);
    for (uint32_t i = 0; i < sizeof code; i++) {
        wrong += code[i] != (i >= 0x1000 ? 0xee : i >= 0x10 && i < 0x110 ? 0x11 : 0);
    }
    for (uint32_t i = 0; i < sizeof data; i++) {
        wrong += data[i] != (i >= 0x3000 ? 0xee : i >= 0x2000 && i < 0x2080 ? 0x22 : 0);
    }
    KTEST_CHECK(wrong == 0);
}

#define NOT_LOADED(change)                      \
    do {                                        \
        struct segment *s = make_elf();         \
        (void)s;                                \
        change;                                 \
        KTEST_CHECK(load_it() == KERR_INVAL);   \
        KTEST_CHECK(code[0x1000] == 0xee && data[0x3000] == 0xee); \
    } while (0)

static void test_bad_programs(void) {
    NOT_LOADED(file[0] = 0);
    NOT_LOADED(file[4] = 2);
    NOT_LOADED(file[18] = 243);
    NOT_LOADED(*(uint32_t *)(file + 28) = 0xfffffff0u);
    NOT_LOADED(*(uint32_t *)(file + 28) = 53);
    NOT_LOADED(*(uint16_t *)(file + 44) = 0xffff);
    NOT_LOADED(*(uint16_t *)(file + 42) = 16);
    NOT_LOADED(s[0].vaddr = 0xbfffffffu);
    NOT_LOADED(s[0].vaddr = 0xc0000f01u);
    NOT_LOADED(s[0].memsz = 0xfffffff0u);
    NOT_LOADED(s[0].filesz = 0x101);
    NOT_LOADED(s[0].offset = SIZE - 8192u - 0xffu);
    NOT_LOADED(s[0].offset = 0xffffff80u);
}

static int show(const char *path) {
    FILE *f = fopen(path, "rb");
    uint64_t *data = malloc(PVR_FWIMAGE_MAX_BYTES);
    struct pvr_fact fact;
    uint32_t size = f == NULL ? 0 : (uint32_t)fread(data, 1, PVR_FWIMAGE_MAX_BYTES, f);
    int rc = pvr_fwimage_open(&img, data, size, CORE, &core, &why);
    printf("%u bytes: rc %d %s; code %u data %u unknown %u\n", size, rc, why, img.code_bytes,
           img.data_bytes, core.unknown);
    for (uint32_t i = 0; rc == KERR_OK && pvr_dump_fact(&core, i, &fact); i++) {
        if (fact.here) {
            printf("%s name=%s value=%llu\n", fact.kind, fact.name, (unsigned long long)fact.value);
        }
    }
    return rc == KERR_OK ? 0 : 1;
}

int main(int argc, char **argv) {
    if (argc == 2) {
        return show(argv[1]);
    }
    KTEST_RUN(test_a_good_image);
    KTEST_RUN(test_bad_images);
    KTEST_RUN(test_bad_counts);
    KTEST_RUN(test_sizes_and_unknown_bits);
    KTEST_RUN(test_names);
    KTEST_RUN(test_loading);
    KTEST_RUN(test_bad_programs);
    return ktest_failures();
}
