/* The ELF loader's parser, fuzzed. A program's image is the most direct
 * input a user hands the kernel; `elf_parse` must refuse or describe it
 * without reading outside it, and a description it gives must stay inside
 * the user range it was given. */
#include <stdlib.h>

#include "core/elf.h"
#include "core/errno.h"
#include "fuzz.h"

#define USER_TOP 0x40000000ull

/* Every segment, and the entry, inside the user range. */
static void must_fit(const struct elf_image *img) {
    if (img->entry >= USER_TOP) {
        abort();
    }
    for (uint32_t i = 0; i < img->nloads; i++) {
        const struct elf_load *l = &img->loads[i];
        if (l->vaddr >= USER_TOP || l->memsz > USER_TOP - l->vaddr || l->filesz > l->memsz) {
            abort();
        }
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    struct elf_image img;
    if (elf_parse(data, size, USER_TOP, &img) != KERR_OK) {
        return 0;
    }
    must_fit(&img);
    if (img.interp_len != 0 && (img.interp_at + img.interp_len > size || data[img.interp_at] != '/' ||
                                data[img.interp_at + img.interp_len - 1u] != 0)) {
        abort(); /* the kernel copies this path out of the file */
    }
    /* Wherever it is put, an accepted placement is inside too. */
    if (elf_place(&img, (virt_t)size << 12, USER_TOP) == KERR_OK) {
        must_fit(&img);
    }
    return 0;
}
