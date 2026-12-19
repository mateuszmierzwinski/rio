/* elf — validates a RISC-V 64 program and describes what to load.
 *
 * Accepts ELF64, little-endian, `EM_RISCV`, in both shapes a linker makes:
 * `ET_EXEC` at the addresses it names (what Go produces for
 * `linux/riscv64`), and `ET_DYN`, which runs wherever it is put — a
 * position-independent program, or the dynamic loader itself. A program that
 * names an interpreter (`PT_INTERP`) is started through it: the kernel loads
 * both and the interpreter runs first (plan B3.1).
 *
 * Every header field that steers loading is checked against the file's
 * length and the top of user space, because the file comes from a
 * filesystem this kernel did not build — a program header that claims a
 * segment runs past the end of the file, or into the kernel's half, is a
 * refusal and not a surprise later.
 *
 * It is a rewrite rather than a widening of the ARM version. ELF64 is not
 * ELF32 with bigger fields: the header's layout differs, and the program
 * header's **flags move from the end to the front** — in ELF32 they follow
 * the sizes, in ELF64 they sit immediately after the type. Patching the
 * offsets would have read a segment's permissions out of its alignment.
 *
 * Pure: it reads the image and copies nothing.
 */
#ifndef MINIKERN_CORE_ELF_H
#define MINIKERN_CORE_ELF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/types.h"

#define ELF_MAX_LOADS 8u

/* One PT_LOAD: file bytes [offset, offset+filesz) land at vaddr, and the
 * rest up to memsz is zero — which is how a .bss arrives. */
struct elf_load {
    virt_t vaddr;
    uint64_t memsz;
    uint64_t offset;
    uint64_t filesz;
    uint32_t prot;  /* PROT_READ/WRITE/EXEC, from p_flags */
};

struct elf_image {
    virt_t entry;
    virt_t phdr_vaddr;  /* AT_PHDR: where the program headers land in memory */
    uint32_t phent;     /* AT_PHENT */
    uint32_t phnum;     /* AT_PHNUM */
    bool movable;       /* ET_DYN: every address counts from where it is placed */
    uint64_t interp_at; /* the interpreter's path in the file, NUL included; */
    uint32_t interp_len; /* 0: it names none */
    uint32_t nloads;
    struct elf_load loads[ELF_MAX_LOADS];
};

/* The longest interpreter path, its terminator included. */
#define ELF_INTERP_MAX 256u

#define PROT_READ 0x1u
#define PROT_WRITE 0x2u
#define PROT_EXEC 0x4u

/* Parses the len-byte file at data. KERR_OK, KERR_NOEXEC for something that
 * is not a RISC-V 64 program, or KERR_INVAL when the headers
 * contradict the file or the address space (`user_top`). */
int elf_parse(const uint8_t *data, size_t len, virt_t user_top, struct elf_image *out);

/* The whole pages an image covers: *low the first, and how many bytes to the
 * end of the last. */
uint64_t elf_span(const struct elf_image *img, virt_t *low);

/* Moves a movable image by `bias`: its segments, entry and header address.
 * KERR_INVAL for an image that must stay where it is, a bias that is not
 * whole pages, or a place that does not end below user_top. */
int elf_place(struct elf_image *img, virt_t bias, virt_t user_top);

#endif
