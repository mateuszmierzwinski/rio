/* `XFSCHECK`, as a program asks for it (ROADMAP §3 L2): the live check of
 * the root through the directory's descriptor, and the contract around it —
 * the report copied out, a report pointer in the kernel's memory refused
 * before any work, and an unprivileged caller turned away (Rule 25). The
 * Go command (userland/quokkaos/cmd/xfscheck) is what a user runs; this is the
 * hostile half, which a Go program cannot aim at kernel addresses.
 *
 * The exit status is a bitmask of the checks that **passed**:
 *   1   the root opened as a directory
 *   2   XFSCHECK ran: rc 0, nothing to repair, inodes checked (a sound image)
 *   4   XFSCHECK with its report in the kernel's memory was EFAULT
 *   8   XFSCHECK from a non-root caller was EPERM
 *   16  XFSREPAIR with its report in the kernel's memory was EFAULT — before any
 *       work, so no repair runs on the board's data here
 *   32  XFSREPAIR from a non-root caller was EPERM
 */
#include <stdint.h>

#define SYS_IOCTL 29
#define SYS_OPENAT 56
#define SYS_WRITE 64
#define SYS_EXIT_GROUP 94
#define SYS_SETRESUID 147

#define AT_FDCWD (-100)
#define O_DIRECTORY 0200000
#define XFSCHECK 0x812058f0u  /* _IOR('X', 240, struct xfscheck_report): minikern's */
#define XFSREPAIR 0x812058f1u /* _IOR('X', 241, …): the live repair */
#define EPERM 1
#define EFAULT 14
#define KERNEL_TEXT 0xffffffc000200000ul
#define INODES_CHECKED 7u /* the count's index in the report */

/* The kernel's report (src/kernel/fdobjects.c): 288 bytes. */
struct xfscheck_report {
    int64_t rc;
    uint64_t fixes;
    uint64_t counts[21];
    char refused[104];
};

static long syscall4(long nr, long a, long b, long c, long d) {
    register long a0 __asm__("a0") = a;
    register long a1 __asm__("a1") = b;
    register long a2 __asm__("a2") = c;
    register long a3 __asm__("a3") = d;
    register long a7 __asm__("a7") = nr;
    __asm__ volatile("ecall" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a3), "r"(a7) : "memory");
    return a0;
}

static void say(const char *s) {
    uint32_t n = 0;
    while (s[n] != '\0') {
        n++;
    }
    (void)syscall4(SYS_WRITE, 1, (long)s, (long)n, 0);
}

static long check(long dir, struct xfscheck_report *r) {
    return syscall4(SYS_IOCTL, dir, (long)XFSCHECK, (long)r, 0);
}

/* The checks a root caller can make: bits 2, 4 and 16. A repair is only
 * asked with its report in kernel memory, which is refused before any work. */
static uint32_t root_checks(long dir) {
    static struct xfscheck_report r;
    uint32_t passed = 0;
    if (check(dir, &r) == 0 && r.rc == 0 && r.fixes == 0 && r.counts[INODES_CHECKED] > 0) {
        passed |= 2u;
        say("xfscheck: the live check of / found nothing\n");
    }
    if (syscall4(SYS_IOCTL, dir, (long)XFSCHECK, (long)KERNEL_TEXT, 0) == -EFAULT) {
        passed |= 4u;
        say("xfscheck: a report in the kernel's memory is EFAULT\n");
    }
    if (syscall4(SYS_IOCTL, dir, (long)XFSREPAIR, (long)KERNEL_TEXT, 0) == -EFAULT) {
        passed |= 16u;
        say("xfscheck: a repair's report in the kernel's memory is EFAULT\n");
    }
    return passed;
}

/* The checks an unprivileged caller makes: bits 8 and 32. */
static uint32_t unprivileged_checks(long dir) {
    static struct xfscheck_report r;
    uint32_t passed = 0;
    if (syscall4(SYS_SETRESUID, 1000, 1000, 1000, 0) != 0) {
        return 0;
    }
    if (check(dir, &r) == -EPERM) {
        passed |= 8u;
        say("xfscheck: an unprivileged caller is refused\n");
    }
    if (syscall4(SYS_IOCTL, dir, (long)XFSREPAIR, (long)&r, 0) == -EPERM) {
        passed |= 32u;
        say("xfscheck: an unprivileged repair is refused\n");
    }
    return passed;
}

void user_main(void) {
    uint32_t passed = 0;
    long dir = syscall4(SYS_OPENAT, AT_FDCWD, (long)"/", O_DIRECTORY, 0);
    passed |= dir >= 0 ? 1u : 0u;
    passed |= dir >= 0 ? root_checks(dir) | unprivileged_checks(dir) : 0u;
    (void)syscall4(SYS_EXIT_GROUP, passed, 0, 0, 0);
}
