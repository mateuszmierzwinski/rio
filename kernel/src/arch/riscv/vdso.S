/* The vDSO: the shared object every program is given, whose one function
 * tells the time without entering the kernel (plan K7.2).
 *
 * `clock_gettime` is the most frequent call a desktop program makes
 * (Firefox, idle: 4,000 a second), and all it needs is the hart's counter
 * and five words the kernel keeps: read in user mode, it is no trap at all.
 * musl and Go's runtime both look for `__vdso_clock_gettime`, version
 * `LINUX_4.15`, in the object AT_SYSINFO_EHDR names, as on Linux.
 *
 * **The image is laid out by hand**, as data: an ELF header, two program
 * headers, the dynamic section and what it names (the SysV hash table both
 * runtimes read, two symbols, their names, the version tables), then the
 * code. The kernel's toolchain cannot post-process a linked object (no
 * objcopy), and an image written out is one whose every byte is in this
 * file. Addresses in it are offsets from its start, so it runs wherever it
 * is mapped. `tests/userland/vdso` finds and calls it as musl does, and Go's
 * runtime finds it by its own reading (the Go gate's programs).
 *
 * The page before the image is the kernel's (`kernel/vdso.h`, struct vvar):
 *    0  changes        odd while the kernel changes the three words below
 *    8  have_epoch     0: the wall clock is the counter
 *   16  epoch_seconds
 *   24  epoch_at_ns    the counter's reading, in ns, at that epoch
 *   32  frequency      the counter's ticks a second
 *   40  coarse_ns      a recent time since boot (the coarse clocks': no
 *                      read of the counter, which the firmware emulates)
 *   48  counter_offset what is added to the counter: a kernel restored from
 *                      hibernation goes on from the time of its snapshot, and
 *                      the counter began at nothing again at the reboot
 */
    .section .rodata.vdso, "a"
    .option norelax
    .balign 4096
    .globl vdso_image
    .globl vdso_image_end
    .set VVAR, vdso_image - 4096
vdso_image:
    /* Elf64_Ehdr */
    .byte 0x7f, 'E', 'L', 'F', 2, 1, 1, 0       /* 64-bit, little endian, version 1, System V */
    .quad 0
    .half 3                                      /* ET_DYN */
    .half 243                                    /* EM_RISCV */
    .word 1
    .quad 0                                      /* e_entry */
    .quad phdrs - vdso_image                     /* e_phoff */
    .quad 0                                      /* e_shoff: no sections */
    .word 5                                      /* e_flags: RVC, double-float ABI */
    .half 64, 56, 2, 64, 0, 0                    /* ehsize, phentsize, phnum, shentsize, shnum, shstrndx */
phdrs:
    .word 1, 5                                   /* PT_LOAD, read and execute */
    .quad 0, 0, 0
    .quad vdso_image_end - vdso_image, vdso_image_end - vdso_image, 4096
    .word 2, 4                                   /* PT_DYNAMIC, read */
    .quad dynamic - vdso_image, dynamic - vdso_image, dynamic - vdso_image
    .quad dynamic_end - dynamic, dynamic_end - dynamic, 8
dynamic:
    .quad 4, hash - vdso_image                   /* DT_HASH */
    .quad 5, dynstr - vdso_image                 /* DT_STRTAB */
    .quad 6, dynsym - vdso_image                 /* DT_SYMTAB */
    .quad 10, dynstr_end - dynstr                /* DT_STRSZ */
    .quad 11, 24                                 /* DT_SYMENT */
    .quad 14, soname - dynstr                    /* DT_SONAME */
    .quad 0x6ffffff0, versym - vdso_image        /* DT_VERSYM */
    .quad 0x6ffffffc, verdef - vdso_image        /* DT_VERDEF */
    .quad 0x6ffffffd, 2                          /* DT_VERDEFNUM */
    .quad 0, 0
dynamic_end:
hash:
    .word 1, 2                                   /* one bucket, two symbols */
    .word 1                                      /* the bucket: symbol 1 */
    .word 0, 0                                   /* neither chains on */
dynsym:
    .quad 0, 0, 0                                /* the null symbol */
    .word name_gettime - dynstr
    .byte 0x12, 0                                /* global, a function */
    .half 1                                      /* defined (no sections: any index but 0) */
    .quad clock_gettime_code - vdso_image
    .quad clock_gettime_end - clock_gettime_code
dynstr:
    .byte 0
name_gettime:
    .asciz "__vdso_clock_gettime"
name_version:
    .asciz "LINUX_4.15"
soname:
    .asciz "linux-vdso.so.1"
dynstr_end:
    .balign 2
versym:
    .half 0, 2                                   /* symbol 1 is of version index 2 */
    .balign 4
verdef:
    .half 1, 1, 1, 1                             /* the base: version 1, VER_FLG_BASE, index 1, one name */
    .word 0x0deebfa1, 20, 28                     /* its name's hash, to its name, to the next */
    .word soname - dynstr, 0
    .half 1, 0, 2, 1                             /* LINUX_4.15: index 2 */
    .word 0x0ae77f75, 20, 0
    .word name_version - dynstr, 0

    .balign 4
/* long __vdso_clock_gettime(clockid_t clock, struct timespec *ts)
 *
 * The clocks that are the counter (1, 4, 7), the wall clock (0), and the
 * coarse ones of each (6, 5), which are the time the kernel last wrote
 * down, are answered here; any other, and a kernel that gave no frequency, is the
 * system call, whose answer (0 or -errno) is this function's. */
clock_gettime_code:
    li      t0, 7
    bgtu    a0, t0, 9f
    li      t0, 0xf3                 /* clocks 0, 1, 4, 5, 6, 7 */
    srl     t0, t0, a0
    andi    t0, t0, 1
    beqz    t0, 9f
1:  auipc   t2, %pcrel_hi(VVAR)
    addi    t2, t2, %pcrel_lo(1b)
    ld      t3, 32(t2)               /* ticks a second */
    beqz    t3, 9f
    li      t4, 1000000000
2:  ld      t6, 0(t2)                /* the kernel is changing the epoch: look again */
    andi    t0, t6, 1
    bnez    t0, 2b
    addi    t5, a0, -5               /* clocks 5 and 6 are the coarse ones */
    li      t0, 1
    bgtu    t5, t0, 6f
    ld      t0, 40(t2)               /* the time the kernel last wrote down */
    divu    t1, t0, t4
    remu    t0, t0, t4
    j       7f
6:  rdtime  t0
    ld      t1, 48(t2)               /* what a restored kernel adds to the counter: 0 on one that booted */
    add     t0, t0, t1
    divu    t1, t0, t3               /* t1: whole seconds since boot */
    remu    t0, t0, t3
    mul     t0, t0, t4
    divu    t0, t0, t3               /* t0: and nanoseconds */
7:  li      t5, 5
    beq     a0, t5, 3f
    bnez    a0, 5f
3:  ld      t5, 8(t2)                /* a wall clock; with no epoch it is the counter */
    beqz    t5, 4f
    mul     t1, t1, t4
    add     t0, t1, t0               /* ns since boot */
    ld      t5, 24(t2)
    bgeu    t0, t5, 8f
    mv      t0, t5                   /* a coarse time from before the clock was set: the epoch itself */
8:  sub     t0, t0, t5               /* ns since the epoch was taken */
    ld      t5, 16(t2)
    divu    t1, t0, t4
    remu    t0, t0, t4
    add     t1, t1, t5
4:  ld      t5, 0(t2)
    bne     t5, t6, 2b               /* the epoch changed under the reading */
5:  sd      t1, 0(a1)
    sd      t0, 8(a1)
    li      a0, 0
    ret
9:  li      a7, 113                  /* clock_gettime, the system call */
    ecall
    ret
clock_gettime_end:
    .balign 8
vdso_image_end:
