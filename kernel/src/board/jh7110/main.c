/* main — the composition root.
 *
 * The one place in the kernel that names concrete adapters: it takes what
 * the firmware passed, builds the ports the core needs, and hands over. The
 * core (src/core) includes nothing from arch/ or board/ and never will.
 *
 * What the firmware gives us is two registers, and both matter:
 *
 *   a0  the hart id. **Not necessarily 0.** QEMU's virt machine picks a boot
 *       hart by lottery, and a machine with a monitor core alongside its
 *       application cores — sifive_u, and the JH7110 with its S7 beside four
 *       U74s — boots on hart 1. The kernel records what it was told and
 *       never assumes.
 *   a1  the physical address of a device tree, which is the only description
 *       of the machine there is. There is no ATAG alternative to tell apart.
 */
#include <stdint.h>

#include "arch/riscv/layout.h"
#include "arch/riscv/mmu.h"
#include "arch/riscv/plic.h"
#include "arch/riscv/timer.h"
#include "arch/riscv/sbi.h"
#include "arch/riscv/sbifw.h"
#include "arch/riscv/trap.h"
#include "board/jh7110/console.h"
#include "board/jh7110/selftest.h"
#include "board/jh7110/uart.h"
#include "drivers/ramdisk.h"
#include "drivers/crg_jh7110.h"
#include "drivers/gpio_jh7110.h"
#include "drivers/nvme.h"
#include "drivers/nvme_io.h"
#include "core/sensorlist.h"
#include "drivers/pci.h"
#include "drivers/virtio_blk.h"
#include "board/jh7110/version.h"
#include "core/kobject.h"
#include "core/bootinfo.h"
#include "core/bootopts.h"
#include "core/cmdline.h"
#include "core/console.h"
#include "core/klog.h"
#include "core/kdl_io.h"
#include "kernel/aliastest.h"
#include "kernel/areas.h"
#include "kernel/backtrace.h"
#include "kernel/kdl.h"
#include "kernel/kdl_cmds.h"
#include "kernel/testarea.h"
#include "kernel/testdev.h"
#include "kernel/testirq.h"
#include "kernel/irqwait.h"
#include "kernel/file.h"
#include "core/display_mode.h"
#include "drivers/ccache_jh7110.h"
#include "drivers/dc8200.h"
#include "drivers/display_jh7110.h"
#include "drivers/display_vsync.h"
#include "kernel/dmamem.h"
#include "kernel/namedarea.h"
#include "kernel/pvr_bo.h"
#include "kernel/pvr_prime.h"
#include "kernel/ports.h"
#include "kernel/pcmdev.h"
#include "kernel/freezetest.h"
#include "kernel/hibernate.h"
#include "kernel/hiddev.h"
#include "kernel/usbaudio.h"
#include "kernel/usbbt.h"
#include "kernel/usbbulk.h"
#include "kernel/usbraw.h"
#include "kernel/usbwifi.h"
#include "kernel/usbconfig.h"
#include "kernel/usbdisk.h"
#include "kernel/usbvideo.h"
#include "kernel/diskctl.h"
#include "kernel/hibresume.h"
#include "kernel/syspower.h"
#include "drivers/inno_hdmi.h"
#include "kernel/drmdev.h"
#include "kernel/displaypause.h"
#include "kernel/virtualvsync.h"
#include "kernel/kmsdev.h"
#include "kernel/fbdev.h"
#include "kernel/pollwait.h"
#include "kernel/filepages.h"
#include "kernel/sysarea.h"
#include "core/bootlogo.h"
#include "core/bootprogress.h"
#include "kernel/fdobjects.h"
#include "lib/kfmt.h"
#include "core/errno.h"
#include "core/fdt.h"
#include "kernel/disk.h"
#include "kernel/irq.h"
#include "kernel/mem.h"
#include "arch/riscv/fp.h"
#include "arch/riscv/smp.h"
#include "drivers/dwmmc.h"
#include "drivers/virtio_net.h"
#include "kernel/klock.h"
#include "kernel/net.h"
#include "kernel/netboot.h"
#include "kernel/netfs_tcp.h"
#include "kernel/overlayfs.h"
#include "drivers/cpufreq_jh7110.h"
#include "kernel/vdso.h"
#include "kernel/fastcall.h"
#include "kernel/filecache.h"
#include "kernel/cpuwhy.h"
#include "kernel/govern.h"
#include "kernel/i2cdev.h"
#include "kernel/gpiodev.h"
#include "kernel/pwmdev.h"
#include "kernel/spidev.h"
#include "kernel/watchdog.h"
#include "kernel/procfiles.h"
#include "drivers/pvr/pvr_power.h"
#include "kernel/pvrdev.h"
#include "core/boardspec.h"
#include "kernel/random.h"
#include "kernel/sched.h"
#include "kernel/swap.h"
#include "kernel/tty.h"
#include "kernel/signal.h"
#include "kernel/slowopen.h"
#include "kernel/syscall.h"
#include "kernel/uspace.h"
#include "kernel/probe.h"
#include "drivers/dwmac.h"
#include "kernel/procfs.h"
#include "kernel/wallclock.h"
#include "drivers/temp_jh7110.h"
#include "drivers/crypto_jh7110.h"
#include "kernel/hwhash.h"
#include "kernel/kcost.h"
#include "kernel/kprof.h"
#include "kernel/statcache.h"
#include "kernel/pcsample.h"
#include "drivers/trng_jh7110.h"
#include "kernel/entropy.h"
#include "drivers/xhci.h"
#include "kernel/pvr_sched.h"
#include "kernel/vpu_node.h"
#include "kernel/vpu_pictures.h"
#include "kernel/vpudev.h"
#include "kernel/jpudev.h"
#include "drivers/wdt_jh7110.h"
#include "drivers/pwm_jh7110.h"
#include "drivers/dmac_jh7110.h"
#include "drivers/pwmdac_jh7110.h"
#include "drivers/i2c_dw.h"
#include "drivers/spi_pl022.h"
#include "drivers/dwmac_probe.h"
#include "kernel/volumes.h"
#include "core/vfs.h"
#include "lib/sha256.h"
#include "kernel/probe.h"
#include "kernel/xfsboot.h"
#include "kernel/xfsmount.h"
#include "core/ports.h"
#include "core/utsname.h"

#include <stdbool.h>

/* The device tree is read where the firmware put it, with a bound: a blob
 * that claims to be larger than this is refused rather than trusted. */
#define FDT_MAX_BYTES (2u * 1024u * 1024u)

static const char *boot_cmdline = "";

/* Says what we are, before anything can go wrong and leave nothing on the
 * wire. The hart id is in the banner because it is the one fact that
 * differs between machines that otherwise look identical. */
static void banner(uint64_t hart) {
    utsname_set_release(MINIKERN_VERSION); /* uname(2) and /proc/version say the same */
    kprintf("\nminikern %s (RISC-V 64, rv64gc), hart %llu\n", MINIKERN_VERSION,
            (unsigned long long)hart);
}

/* What the firmware is willing to do for us. Probed rather than assumed:
 * a kernel that takes SRST for granted and finds it absent cannot even
 * power the machine off, and one that takes HSM for granted brings up no
 * other cores and says nothing about why. */
static void report_firmware(void) {
    kprintf("sbi: timer %s, hart-state %s, reset %s, debug-console %s, remote-fence %s\n",
            sbi_probe_extension(SBI_EXT_TIME) ? "yes" : "no",
            sbi_probe_extension(SBI_EXT_HSM) ? "yes" : "no",
            sbi_probe_extension(SBI_EXT_SRST) ? "yes" : "no",
            sbi_probe_extension(SBI_EXT_DBCN) ? "yes" : "no",
            /* **The one whose absence is silent.** Without RFENCE a
             * mapping removed on one hart stays in another hart's TLB, and
             * a stale translation does not fault — it reads the wrong page.
             * Every other extension here announces itself by failing
             * loudly; this one announces itself by corrupting memory, so it
             * is worth a word in the boot log. */
            mmu_can_flush_remotely() ? "yes" : "**NO**");
}

/* Reads the machine's own description. Everything after this point knows
 * how much memory there is and what the operator asked for. */
static void read_bootinfo(uint64_t dtb, struct bootinfo *info) {
    int rc = bootinfo_from_fdt((const void *)(uintptr_t)dtb, FDT_MAX_BYTES, info);
    if (rc != KERR_OK || info->source != BOOTINFO_FDT) {
        kprintf("boot: no usable device tree at %016llx (rc %d)\n", (unsigned long long)dtb, rc);
        return;
    }
    boot_cmdline = info->cmdline != NULL ? info->cmdline : "";
    kprintf("boot: device tree at %016llx, %u bytes\n", (unsigned long long)dtb, info->block_size);
    kprintf("mem: %llu MiB at %016llx\n", (unsigned long long)(info->mem_size / (1024u * 1024u)),
            (unsigned long long)info->mem_base);
    if (boot_cmdline[0] != '\0') {
        kprintf("cmdline: \"%s\"\n", boot_cmdline);
    }
}

/* Where the table allocator may carve its pages from: immediately above the
 * kernel image. Two mebibytes is far more than the identity map needs (it
 * uses gigapages where it can), and it is reclaimed by nothing because the
 * kernel's own map lives as long as the machine. */
#define TABLE_ARENA_BYTES (2u * 1024u * 1024u)

/* Ticks a second. 100 is enough to schedule by and cheap enough that the
 * handler's cost is noise; the ARM kernel used 1000 and spent measurably
 * more time in the tick than in the work it was timing. */
#define TICK_HZ 100u


/* The first page after the kernel image, physically: where the table arena
 * goes. `__kernel_end` is a linked — high — address, so the image's
 * physical bounds are asked for. */
static uint64_t arena_after_the_image(void) {
    phys_t image_at = 0;
    uint64_t image_size = 0;
    mmu_kernel_phys_range(&image_at, &image_size);
    return (image_at + image_size + PAGE_SIZE - 1u) & ~(PAGE_SIZE - 1u);
}

/* Turns translation on, and says what it cost.
 *
 * Deliberately after the trap vector is installed: if the new table were
 * wrong in a way that faults rather than one that stops fetching, a handler
 * exists to say so. And deliberately before the self-tests, so those faults
 * are taken with paging on. */
/* Folds bytes into a 64-bit value (splitmix64 per byte): every input bit
 * reaches every output bit, so a seed's entropy is not lost to a sum. */
static uint64_t fold_seed(uint64_t h, const uint8_t *bytes, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        h += 0x9e3779b97f4a7c15ull + bytes[i];
        h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9ull;
        h = (h ^ (h >> 27)) * 0x94d049bb133111ebull;
        h ^= h >> 31;
    }
    return h;
}

/* Mixes in /chosen's `prop` when the firmware gave one, and **wipes it**,
 * as Linux does: the blob stays in memory, and a seed that outlives its use
 * is a seed something else can read back. */
static bool take_chosen_seed(const struct fdt *fdt, const char *prop, uint64_t *h) {
    struct fdt_prop p;
    bool any = false;
    if (fdt_get_prop(fdt, "/chosen", prop, &p) != KERR_OK || p.len == 0) {
        return false;
    }
    *h = fold_seed(*h, p.value, p.len);
    for (uint32_t i = 0; i < p.len; i++) {
        any = any || p.value[i] != 0;
        ((uint8_t *)(uintptr_t)p.value)[i] = 0;
    }
    return any; /* a placeholder of zeroes is no seed */
}

/* The seed for the direct map's place, needed before translation and so
 * before the entropy pool: the firmware's `/chosen` `kaslr-seed` and
 * `rng-seed` when it gives them (U-Boot does with an RNG driver), always
 * mixed with the time counter, which alone is a few bits. *strong says
 * whether a firmware seed was there. */
static uint64_t kaslr_seed(uint64_t dtb, bool *strong) {
    struct fdt fdt;
    uint64_t t, h;
    __asm__ volatile("rdtime %0" : "=r"(t));
    h = fold_seed(0, (const uint8_t *)&t, sizeof t);
    *strong = false;
    if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) == KERR_OK) {
        bool k = take_chosen_seed(&fdt, "kaslr-seed", &h);
        bool r = take_chosen_seed(&fdt, "rng-seed", &h);
        *strong = k || r;
    }
    return h | 1u; /* never 0, which means "fixed" */
}

static void bring_up_translation(const struct bootinfo *info, uint64_t dtb) {
    uint64_t arena = arena_after_the_image();
    bool fixed = cmdline_has(boot_cmdline, "minikern.nokaslr"), strong = false;
    int rc;
    if (info->source != BOOTINFO_FDT || info->mem_size == 0) {
        kprintf("mmu: no memory map, so translation stays off\n");
        return;
    }
    mmu_set_table_arena(arena, TABLE_ARENA_BYTES);
    mmu_randomise_direct_map(fixed ? 0u : kaslr_seed(dtb, &strong));
    rc = mmu_init(info->mem_base, info->mem_size);
    if (rc != KERR_OK) {
        kprintf("mmu: could not build the kernel map (rc %d); translation stays off\n", rc);
        return;
    }
    kprintf("mmu: sv39 on, %u table pages, kernel text read-execute\n", mmu_table_pages_used());
    kprintf("mmu: direct map at %016llx%s\n", (unsigned long long)mmu_direct_map_base(),
            fixed ? " (fixed: minikern.nokaslr)"
                  : (strong ? " (randomised: firmware seed and timer)"
                            : " (randomised, timer-seeded only: weak; no /chosen seed)"));
}

/* The frame allocator and the heap, over the memory that is left.
 *
 * After translation, because the arena the page tables came from has to be
 * reserved and its size is only known once they are built. Every frame
 * starts out used and the free ones are released, so a reservation nobody
 * wrote loses memory rather than handing out memory in use (kernel/mem.h). */
/* A program the boot loader fetched into DRAM, as `<address>:<length>`.
 *
 * **The way a new test program reaches the board without a new SD card.**
 * U-Boot already has a network — it is how the kernel image itself arrives —
 * so it can `wget` a second file just as easily, and the kernel can build a
 * process from a buffer (`uspace_build_elf` takes one; reading a file is
 * only how the filesystem path gets there). That removes the dependency this
 * hunt was stuck behind: the fast reproducer is a Go binary, the card is the
 * only filesystem, and writing to the card is the operator's to do.
 *
 * Both numbers are hexadecimal, which `cmdline_number` reads since the
 * `minikern.isolate` fix. The range is **reserved before anything is
 * allocated**, because the frame allocator would otherwise hand out the
 * very memory the program is sitting in. */
static phys_t loaded_at;
static uint64_t loaded_bytes;
static phys_t disk_image_at;
static uint64_t disk_image_bytes;

/* An `<address>:<length>` pair from the command line, both hexadecimal.
 *
 * Shared by the two things the boot loader can leave in memory — a program
 * and a filesystem image — because they differ only in what the kernel does
 * with the bytes. A bare address is refused: without a length there is
 * nothing to reserve and nothing to bound a read by, and guessing either is
 * how a plausible-looking range turns into a fault somewhere else. */
static bool find_a_loaded_range(const char *key, phys_t *at, uint64_t *bytes) {
    size_t len = 0;
    const char *spec = cmdline_value(boot_cmdline, key, &len);
    size_t n = 0;
    if (spec == NULL || len == 0) {
        return false;
    }
    while (n < len && spec[n] != ':') {
        n++;
    }
    if (n == len) {
        return false;
    }
    *at = (phys_t)cmdline_number_in(spec, n, 0);
    *bytes = cmdline_number_in(spec + n + 1u, len - n - 1u, 0);
    if (*at == 0 || *bytes == 0) {
        *at = 0;
        *bytes = 0;
        return false;
    }
    return true;
}

static uint64_t restore_dtb; /* the tree, for the relay hart */

/* Another hart than `not`, from the tree, to relay a restore; UINT64_MAX
 * when there is none. */
static uint64_t relay_hart(uint64_t not) {
    struct fdt fdt;
    if (fdt_open(&fdt, (const void *)(uintptr_t)restore_dtb, FDT_MAX_BYTES) != KERR_OK ||
        smp_enumerate(&fdt, not) != KERR_OK) {
        return UINT64_MAX;
    }
    for (uint32_t i = 0; i < smp_hart_count(); i++) {
        if (smp_hart(i)->startable && smp_hart(i)->has_sv39) {
            return smp_hart(i)->id;
        }
    }
    return UINT64_MAX;
}

/* A hibernation image on the root volume restored, before anything writes
 * the volume (S1.5): returns only when there is none, or it was refused.
 * `minikern.noresume` forgets it instead. */
static void restore_a_hibernated_kernel(uint64_t dtb) {
    static const struct hibresume_ports ports = {nvme_quiesce, relay_hart};
    restore_dtb = dtb;
    if (cmdline_has(boot_cmdline, "minikern.noresume")) {
        hibresume_forget("/hibernate");
        return;
    }
    hibresume_try("/hibernate", &ports);
}

static void bring_up_memory(const struct bootinfo *info) {
    kobject_init(); /* before anything that has a name: threads, processes */
    uint64_t arena = arena_after_the_image();
    if (mem_init(info, arena, TABLE_ARENA_BYTES) != KERR_OK) {
        kprintf("mem: no usable memory map\n");
        return;
    }
    if (find_a_loaded_range("minikern.loadat", &loaded_at, &loaded_bytes)) {
        mem_reserve_range(loaded_at, loaded_bytes);
        kprintf("init: a program is already in memory at %016llx, %llu bytes\n",
                (unsigned long long)loaded_at, (unsigned long long)loaded_bytes);
    }
    if (find_a_loaded_range("minikern.diskat", &disk_image_at, &disk_image_bytes)) {
        mem_reserve_range(disk_image_at, disk_image_bytes);
        disk_use_ram(disk_image_at, disk_image_bytes);
        kprintf("disk: a filesystem image is in memory at %016llx, %llu bytes\n",
                (unsigned long long)disk_image_at, (unsigned long long)disk_image_bytes);
    }
    areas_start((uint32_t)cmdline_number(boot_cmdline, "minikern.contig", AREAS_POOL_MIB));
    kprintf("mem: %u of %u pages free (%u MiB of %u MiB)\n", mem_free_pages_count(),
            mem_total_pages(), mem_free_pages_count() / 256u, mem_total_pages() / 256u);
}

/* Arms the SD controller's interrupt, if that is the disk in use.
 *
 * A wrapper rather than a direct call, because the disk may be the NVMe
 * drive or a RAM image — and arming an interrupt for a controller nothing
 * is reading would install a handler for a device that will never raise. */
static void poll_tty_from_beat(void);
/* Typed bytes arrive by the UART's interrupt, so the terminal is not polled. */
static bool tty_by_interrupt;

/* Transmit room, and typed bytes for the terminal. */
static void on_uart_interrupt(void *self) {
    (void)self;
    if (jh7110_uart_on_interrupt()) {
        ktty_poll();
    }
}

/* **A program's console output is queued, not waited for** (ROADMAP §8,
 * long work under the lock): its `write` copies into the UART driver's ring
 * and the transmit interrupt feeds the FIFO, so the writer holds the kernel
 * lock for a copy rather than ~87 µs a byte. Kernel lines stay synchronous.
 * `minikern.consolesync` is the control. */
static void queue_the_console_output(uint64_t dtb) {
    static const struct irq_handler handler = {.handle = on_uart_interrupt, .name = "uart0_irq"};
    struct fdt fdt;
    uint32_t source;
    if (cmdline_has(boot_cmdline, "minikern.consolesync") || jh7110_uart_path()[0] == '\0' ||
        fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
        return;
    }
    source = fdt_get_u32(&fdt, jh7110_uart_path(), "interrupts", 0u);
    if (source == 0u || irq_register(source, &handler) != KERR_OK) {
        kprintf("uart: no transmit interrupt (source %u); program output stays synchronous\n",
                source);
        return;
    }
    /* `minikern.uartfifo=<n>` names the FIFO depth, for measuring it: the
     * part's parameter register reads 0, which is "not implemented". */
    /* Typed bytes by the same interrupt: the terminal's 10 ms poll goes. */
    jh7110_uart_interrupt_on_receive();
    tty_by_interrupt = true;
    timer_remove_housekeeping_hook(poll_tty_from_beat);
    kprintf("uart: program output queued, transmit interrupt %u, %u-byte FIFO\n", source,
            jh7110_uart_start_queueing(
                (uint32_t)cmdline_number(boot_cmdline, "minikern.uartfifo", 0u)));
}

static int dwmmc_use_interrupts_if_present(uint64_t dtb) {
    const char *kind = disk_present() ? disk_kind() : NULL;
    /* `disk_kind` is the probe's own word for what it attached, which is
     * the only thing that distinguishes the card from the NVMe drive or a
     * RAM image here. */
    if (kind == NULL || kind[0] != 's' || kind[1] != 'd') {
        return KERR_NODEV;
    }
    {
        struct fdt fdt;
        if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
            return KERR_INVAL;
        }
        return dwmmc_use_interrupts(&fdt);
    }
}

/* The same for the NVMe drive, which is a separate call because the two
 * devices are never both the attached disk and each reads its interrupt from
 * a different place: the card's is its own node's, the drive's is the PCIe
 * host bridge's. */
static int nvme_use_interrupts_if_present(uint64_t dtb) {
    const char *kind = disk_present() ? disk_kind() : NULL;
    if (kind == NULL || kind[0] != 'n') {
        return KERR_NODEV;
    }
    {
        struct fdt fdt;
        if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
            return KERR_INVAL;
        }
        return nvme_use_interrupts(&fdt);
    }
}

/* The kept log, copied out for the disk: one buffer for both places it goes. */
static char klog_text[KLOG_BYTES];

/* Writes the boot's log to `/var/log/kernel.0.log`, rotating what is there.
 *
 * **Why the kernel does this itself.** Everything interesting about a boot
 * happens before there is a program to read a log, and on a board whose
 * console is a serial cable the only record is whoever was watching. Keeping
 * the lines in memory and writing them once there is a filesystem is the
 * difference between a log and a transcript.
 *
 * **Right after the root filesystem is mounted and before init**, which is
 * the only window where it is both possible and complete: before the mount
 * there is nowhere to write, and after init the log would be missing
 * whatever init did to earn the attention of whoever is reading it.
 *
 * Rotation runs **downwards from the oldest**: `kernel.8.log` becomes
 * `kernel.9.log`, then 7 becomes 8, and so on to 0 becoming 1, so that
 * nothing is overwritten before it has been copied. This boot is always
 * `.0`. Ten boots is enough to compare a failure against the last time it
 * worked, which is what anybody actually does with these.
 *
 * **Each move is logged**, which is not ceremony: the log that records the
 * rotation is the log being rotated, so those lines are the only evidence
 * afterwards of which boot went where. A reader looking at `kernel.3.log`
 * can see it was once `.2` and when.
 *
 * `/var/log` is **not created** if it is missing, because this writer has no
 * `mkdir`. The log then stays in memory and says so — a kernel that wrote
 * its log into the root directory instead would be putting its files among
 * a user's, which is worse than a clear refusal.
 */
static void put_the_boot_log_on_disk(void) {
    char name[24];
    uint32_t n;
    int rc;
    if (klog_entries() == 0) {
        return;
    }
    /* `minikern.nodisklog`: for a boot that must not write to the disk it
     * mounted — a probe of a drive that holds somebody's data. */
    if (cmdline_has(boot_cmdline, "minikern.nodisklog")) {
        kprintf("klog: kept in memory (minikern.nodisklog)\n");
        return;
    }
    /* Rotate downwards from the oldest, so that nothing is overwritten
     * before it has been copied. Reading each one back costs a little and
     * means the rotation cannot lose a boot to a failed write halfway. */
    {
        uint32_t moved = 0;
        for (uint32_t i = KLOG_KEEP_BOOTS; i-- > 1u;) {
            uint8_t *older = NULL;
            uint32_t size = 0;
            char from[32], to[24];
            kfmt_snprintf(from, sizeof from, "/var/log/kernel.%u.log", i - 1u);
            kfmt_snprintf(to, sizeof to, "kernel.%u.log", i);
            if (xfsmount_read_file(from, (uint32_t)sizeof klog_text, &older, &size) != KERR_OK) {
                continue; /* that boot was never written; nothing to move */
            }
            rc = xfsmount_write_into("/var/log", to, older, size);
            kfree(older);
            if (rc != KERR_OK) {
                /* Said rather than skipped: a rotation that half happened
                 * leaves two boots claiming the same number, and the next
                 * reader needs to know which one lied. */
                klog(KLOG_WARN, "klog: kernel.%u.log could not become kernel.%u.log (rc %d)\n",
                     i - 1u, i, rc);
                continue;
            }
            klog(KLOG_INFO, "klog: rotated kernel.%u.log to kernel.%u.log, %u bytes\n", i - 1u, i,
                 size);
            moved++;
        }
        klog(KLOG_NOTICE, "klog: %u earlier boot%s rotated; this one becomes kernel.0.log\n",
             moved, moved == 1u ? "" : "s");
    }
    /* **Made if it is not there**, rather than reported as missing: a log
     * the kernel keeps and cannot store is a log nobody reads. Every
     * component, because a fresh filesystem has neither `/var` nor
     * `/var/log`, and an existing one is not an error. */
    rc = xfsmount_mkdir_p("/var/log");
    if (rc != KERR_OK) {
        kprintf("klog: /var/log could not be made (rc %d); the log stays in memory\n", rc);
        return;
    }
    /* **The snapshot is taken after the rotation**, so that this boot's
     * own file contains the lines describing where the others went. Taken
     * before, `kernel.0.log` would be the one file that cannot say what the
     * rotation did. */
    n = klog_all(klog_text, (uint32_t)sizeof klog_text);
    kfmt_snprintf(name, sizeof name, "kernel.0.log");
    rc = xfsmount_write_into("/var/log", name, klog_text, n);
    if (rc != KERR_OK) {
        /* Named, with the reason, because "could not write the log" sends
         * the reader to guess between a missing directory, a read-only
         * mount and a full disk. */
        kprintf("klog: /var/log/%s could not be written (rc %d); the log stays in memory\n", name,
                rc);
        return;
    }
    kprintf("klog: %u bytes of this boot written to /var/log/%s%s\n", n, name,
            klog_dropped() > 0 ? " (the start was dropped: the buffer filled)" : "");
}

/* A boot that checked or repaired a volume (R6) also leaves its whole log
 * on the boot partition, as `/boot/xfsrepair.log`, overwriting the last.
 *
 * **Because the root may not take it.** A repair that refused, or `check`
 * on a root flagged `NEEDSREPAIR`, leaves the root read-only, and then
 * `/var/log` cannot hold the one log that says why; the FAT boot partition
 * is written either way and is readable over SFTP from the running system.
 * Written even under `minikern.nodisklog`: that option protects the root. */
static void keep_the_repair_report_on_boot(void) {
    uint32_t n;
    int rc;
    if (xfsboot_runs() == 0) {
        return;
    }
    n = klog_all(klog_text, (uint32_t)sizeof klog_text);
    (void)xfsmount_unlink_path("/boot/xfsrepair.log"); /* a write at 0 keeps a longer tail */
    rc = xfsmount_write_into("/boot", "xfsrepair.log", klog_text, n);
    if (rc == KERR_OK) {
        rc = volumes_flush_fat();
    }
    kprintf("klog: this boot's repair report %s /boot/xfsrepair.log (rc %d)\n",
            rc == KERR_OK ? "written to" : "NOT written to", rc);
}

/* The kernel debugger (kernel/kdl.h), from the moment there is a UART.
 * `minikern.kdltest=panic` then takes a fault on purpose, to land in it. */
#ifdef MINIKERN_HARDENED
/* A hardened build (`--define=minikern_hardened=1`) has no debugger: nobody at
 * the console may stop the machine or read its memory, and a panic names its
 * cause and no address. Nothing refers to KDL's commands or to the symbols
 * then, so the linker leaves them out. */
static void on_panic(const struct trapframe *tf) {
    kprintf("PANIC: %s; stopped\n", trap_cause_name(tf->scause));
}

static void install_the_debugger(void) {
    trap_set_panic_hook(on_panic);
}
#else
/* A panic says how it came about before anybody asks, debugger or not. */
static void on_panic(const struct trapframe *tf) {
    trap_dump(tf);
    backtrace_of_panic(tf);
    kdl_enter_panic(tf);
}

static void install_the_debugger(void) {
    struct kdl_uart_port port;
    struct kdl_config config = {.uart = &port, .while_waiting = watchdog_keep_alive};
    if (!jh7110_uart_kdl_port(&port)) {
        return;
    }
    config.break_option = cmdline_value(boot_cmdline, "minikern.kdlbreak", &config.break_length);
    kdl_init(&config);
    kdl_cmds_install();
    backtrace_install();
    areas_install_commands();
    klock_set_debugger(kdl_stop_here, kdl_listen);
    trap_set_panic_hook(on_panic);
}
#endif

static void bring_up_the_debugger(void) {
    install_the_debugger();
#ifndef __clang_analyzer__ /* the analysers' "fixed address" is this test's whole point */
    if (cmdline_equals(boot_cmdline, "minikern.kdltest", "panic")) {
        *(volatile uint32_t *)0x7777777700000000ull = 1u; /* no address at all */
    }
#endif
}

/* Takes the board's own UART over from the firmware's console.
 *
 * Deliberately after translation is on, because the UART's registers have to
 * be mapped — and deliberately **not** fatal: a board whose tree names no
 * 16550 keeps the SBI console, which is slower and works. A kernel that goes
 * silent because it could not find a better way to speak has made the
 * situation worse. */
static void adopt_the_real_uart(uint64_t dtb) {
    struct console_port port;
    struct board_spec spec;
    struct fdt fdt;
    /* `minikern.uart=sbi` keeps the firmware's console and never touches the
     * hardware. It exists because on a real board the two are not equally
     * trustworthy: the firmware's console is known to work — it printed the
     * banner — and this driver is the new thing. When output turned to
     * fragments on first contact with a VisionFive 2, this was what
     * separated "the kernel is stuck" from "the kernel is fine and cannot
     * be heard". */
    if (cmdline_has(boot_cmdline, "minikern.uart=sbi")) {
        kprintf("uart: keeping the firmware's console (minikern.uart=sbi)\n");
        return;
    }
    board_spec_parse(boot_cmdline, &spec);
    if (spec.has_uart) {
        if (jh7110_uart_init_at(spec.uart_base, spec.uart_shift, spec.uart_width, &port) != KERR_OK) {
            kprintf("uart: earlycon= could not be mapped; keeping the firmware's console\n");
            return;
        }
    } else if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK ||
               jh7110_uart_init(&fdt, &port) != KERR_OK) {
        kprintf("uart: no 16550 in the device tree; keeping the firmware's console\n");
        return;
    }
    console_attach(&port);
    klock_set_raw_putc(jh7110_uart_putc_raw);
    bring_up_the_debugger();
    kprintf("uart: %s at %016llx, taken over from sbi\n", jh7110_uart_path(),
            (unsigned long long)jh7110_uart_base());
}

/* The interrupt controller and the tick.
 *
 * Both come from the device tree: the PLIC's address and — the part nobody
 * can guess — **which context this hart's supervisor interrupts arrive in**,
 * which is a position in the controller's own list and not the hart id. The
 * timer's frequency likewise, because the counter's rate is a property of the
 * machine and nothing in the ISA states it.
 *
 * Interrupts are enabled last, deliberately: a kernel that opens the gate
 * before it has a handler for what comes through it crashes in the one place
 * where it cannot explain itself. */
static void bring_up_interrupts(uint64_t dtb, uint64_t hart) {
    struct board_spec spec;
    struct fdt fdt;
    if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
        return;
    }
    if (plic_init(&fdt, hart) != KERR_OK) {
        kprintf("plic: not found in the device tree; devices cannot interrupt\n");
    } else {
        kprintf("plic: at %016llx, hart %llu uses context %u\n",
                (unsigned long long)plic_base(), (unsigned long long)hart, plic_context());
    }
    board_spec_parse(boot_cmdline, &spec);
    if ((spec.timebase != 0 ? timer_init_at(spec.timebase, TICK_HZ) : timer_init(&fdt, TICK_HZ)) !=
        KERR_OK) {
        kprintf("timer: the tree does not say the counter's frequency; no tick\n");
        return;
    }
    kprintf("timer: %llu Hz counter, %u ticks a second\n",
            (unsigned long long)timer_frequency(), timer_hz());
    trap_enable_interrupts();
}

/* Waits for the tick to prove itself.
 *
 * `minikern.ticks=<n>` waits for n timer interrupts and reports how long
 * they took by the counter, which is the only way to show that interrupts
 * are *arriving* rather than merely that the timer was armed. A tick that is
 * armed and never delivered looks identical in a boot log — and on the
 * architecture this came from, that was the shape of a real bug: a core
 * whose interrupt controller it had not initialised ticked for ever without
 * ever entering the kernel.
 *
 * It gives up rather than hanging, because a kernel that waits for ever for
 * an interrupt tells you nothing about why it never came. */
static void wait_for_ticks(void) {
    size_t len = 0;
    const char *v = cmdline_value(boot_cmdline, "minikern.ticks", &len);
    uint64_t want = 0, start_ns, deadline, base;
    if (v == NULL) {
        return;
    }
    for (size_t i = 0; i < len; i++) {
        want = v[i] >= '0' && v[i] <= '9' ? want * 10u + (uint64_t)(v[i] - '0') : want;
    }
    start_ns = timer_ns();
    /* **From a baseline**, not from the counter's absolute value: ticks have
     * been arriving since the timer was initialised, and anything that runs
     * before this — bringing up a disk, starting the other harts — takes
     * time that shows up as ticks already counted. The absolute value is
     * therefore a measure of how long the boot took, where what is wanted is
     * the rate. */
    base = timer_ticks();
    /* Twice as long as it should take, by the counter — not by a spin count,
     * which measures the host's speed rather than the guest's clock. */
    deadline = timer_now() + 2u * want * (timer_frequency() / (timer_hz() == 0 ? 1 : timer_hz()));
    while (timer_ticks() - base < want && timer_now() < deadline) {
        __asm__ volatile("wfi");
        timer_forget_the_cycles();
    }
    if (timer_ticks() - base < want) {
        kprintf("tick: only %llu of %llu ticks arrived — interrupts are not being delivered"
                " (hart %llu index %u, %llu ticks across all harts)\n",
                (unsigned long long)(timer_ticks() - base), (unsigned long long)want,
                (unsigned long long)smp_this_hart(), smp_hart_index(),
                (unsigned long long)timer_ticks_all_harts());
        return;
    }
    kprintf("tick: %llu ticks in %llu ms, %llu irqs dispatched, %llu spurious\n",
            (unsigned long long)(timer_ticks() - base),
            (unsigned long long)((timer_ns() - start_ns) / 1000000u),
            (unsigned long long)irq_count(), (unsigned long long)irq_spurious());
}

/* Storage, and a round trip through it if asked.
 *
 * A machine with no disk is the ordinary case for a kernel that netboots, so
 * that is reported once and is not a failure. `minikern.disktest` writes a
 * pattern to the **last** sector, reads it back and restores the original —
 * the last, because a filesystem lives at the beginning and a test that
 * scribbles on sector 0 destroys what the next test wants to read. */
static void bring_up_network(uint64_t dtb);
static void poll_net_from_tick(void);
/* The network device's receive interrupt is wired: no 10 ms poll needed. */
static bool net_irq_armed;

/* The pins a netboot is held to, read before the session starts. **False
 * when one was given and does not parse**: carrying on would boot unpinned
 * — any server on the LAN choosing the root — while the operator believes
 * the pin is in force. */
static bool pin_netboot(void) {
    size_t len = 0;
    const char *v = cmdline_value(boot_cmdline, "minikern.rootfs.sha256", &len);
    if (v != NULL && knetboot_expect(v, len) != KERR_OK) {
        kprintf("netboot: minikern.rootfs.sha256 is not 64 hex characters; not netbooting\n");
        return false;
    }
    v = cmdline_value(boot_cmdline, "minikern.netboot.key", &len);
    if (v != NULL && knetboot_require_key(v, len) != KERR_OK) {
        kprintf("netboot: minikern.netboot.key is not 64 hex characters; not netbooting\n");
        return false;
    }
    return true;
}

/* `minikern.netboot[=<server ip>]`: the root filesystem from an MKNB server
 * (src/go/tools/mknbserver), as the RAM disk the disk layer then prefers.
 * The network comes up early for it; its normal bring-up later is a no-op. */
static bool netboot_root(uint64_t dtb) {
    size_t len = 0;
    const char *v = cmdline_value(boot_cmdline, "minikern.netboot", &len);
    ip4_t pinned = 0;
    phys_t at = 0;
    uint32_t bytes = 0;
    if (v == NULL) {
        return false;
    }
    if (len > 0 && ip4_parse(v, (uint32_t)len, &pinned) != KERR_OK) {
        kprintf("netboot: \"minikern.netboot=\" wants an IPv4 address; sweeping instead\n");
        pinned = 0;
    }
    if (!pin_netboot()) {
        return false;
    }
    bring_up_network(dtb);
    if (knetboot_fetch(pinned, poll_net_from_tick, &at, &bytes) != KERR_OK) {
        return false;
    }
    disk_use_ram(at, bytes);
    return true;
}

static void bring_up_storage(uint64_t dtb) {
    size_t kindlen = 0;
    const char *kind = cmdline_value(boot_cmdline, "minikern.disk", &kindlen);
    dwmmc_set_trace(cmdline_has(boot_cmdline, "minikern.mmctrace"));
    dwmmc_set_single_writes(cmdline_has(boot_cmdline, "minikern.sdsinglewrites"));
    /* `minikern.sdhs=0`: default speed, the control for high-speed mode. */
    dwmmc_allow_high_speed(cmdline_number(boot_cmdline, "minikern.sdhs", 1u) != 0);
    if (netboot_root(dtb)) {
        kind = "ram";
        kindlen = 3;
    }
    disk_prefer(kind, (uint32_t)kindlen);
    disk_set_cache_blocks((uint32_t)cmdline_number(boot_cmdline, "minikern.blockcache", 0u));
    xfsmount_keep_names(!cmdline_has(boot_cmdline, "minikern.nonames"));
    struct fdt fdt;
    const struct blockdev *dev;
    if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
        return;
    }
    if (disk_attach(&fdt) != KERR_OK) {
        kprintf("disk: none attached\n");
        if (pci_ready() && cmdline_has(boot_cmdline, "minikern.pciscan")) {
            pci_list();
        }
        return;
    }
    dev = disk_device();
    if (pci_ready()) {
        kprintf("pci: ecam at %016llx, %u functions\n", (unsigned long long)pci_ecam_base(),
                pci_functions_seen());
        if (cmdline_has(boot_cmdline, "minikern.pciscan")) {
            pci_list();
        }
    }
    kprintf("disk: %s %s, %llu sectors of %u bytes (%llu MiB)\n", disk_kind(),
            disk_kind()[0] == 'n' ? nvme_model()
            : disk_kind()[0] == 'S' ? "card"
                                    : virtio_blk_path(),
            (unsigned long long)dev->blocks, dev->block_size,
            (unsigned long long)(dev->blocks * dev->block_size / (1024u * 1024u)));
    if (cmdline_has(boot_cmdline, "minikern.disktest")) {
        int rc = disk_selftest();
        kprintf("disk: round trip %s\n", rc == KERR_OK ? "ok" : "FAILED");
    }
}

/* The filesystem, if the disk has one.
 *
 * A disk with no XFS on it is not a failure — it is a blank disk, which is
 * what a board ships with — so each refusal is reported as the diagnosis it
 * is rather than as "mount failed". The implementation **refuses a dirty
 * log** rather than replaying it, and that refusal is the one most worth
 * naming: it means the filesystem was not unmounted cleanly and this kernel
 * will not guess at what was in flight (kernel/xfsmount.h). */
static bool parse_pin(const char *spec, size_t len, uint32_t *at, uint32_t *first,
                      uint32_t *second);
static void checksum_a_file(void);

/* Reads sequentially from the attached disk and reports what it managed.
 *
 * `minikern.diskbench=<mebibytes>:<blocks per read>` — the second number is
 * the point. A driver that issues one command per block and one that issues
 * one command per sixteen do the same work at the device and a very
 * different amount of work around it, and the only way to know which
 * dominates is to vary it on the hardware rather than reason about it.
 *
 * Reads only, and nothing is written: a benchmark that writes to the
 * operator's disk to find out how fast it is has misunderstood the
 * question. */
static uint8_t bench_buffer[1024u * 1024u] __attribute__((aligned(4096))); /* up to 1 MiB a read */

static void run_disk_benchmark(void) {
    size_t len = 0;
    const char *spec = cmdline_value(boot_cmdline, "minikern.diskbench", &len);
    uint32_t at = 0, mebibytes = 0, per_read = 0;
    const struct blockdev *dev = disk_device();
    uint64_t started, elapsed_ms, blocks, done = 0;
    if (spec == NULL || !disk_present() || dev == NULL) {
        return;
    }
    if (!parse_pin(spec, len, &at, &mebibytes, &per_read) || mebibytes == 0) {
        return;
    }
    per_read = per_read == 0 ? 1u : per_read;
    if ((uint64_t)per_read * dev->block_size > sizeof bench_buffer) {
        per_read = (uint32_t)(sizeof bench_buffer / dev->block_size);
    }
    blocks = ((uint64_t)mebibytes << 20) / dev->block_size;
    blocks = blocks > dev->blocks ? dev->blocks : blocks;
    started = timer_ns();
    while (done < blocks) {
        uint32_t n = (uint64_t)per_read > blocks - done ? (uint32_t)(blocks - done) : per_read;
        if (dev->read(dev->self, done, n, bench_buffer) != KERR_OK) {
            kprintf("bench: read of %u blocks at %llu failed\n", n, (unsigned long long)done);
            return;
        }
        done += n;
    }
    elapsed_ms = (timer_ns() - started) / 1000000u;
    elapsed_ms = elapsed_ms == 0 ? 1u : elapsed_ms;
    kprintf("bench: %llu KiB in %llu ms, %llu KiB/s, %u blocks a read\n",
            (unsigned long long)((done * dev->block_size) / 1024u),
            (unsigned long long)elapsed_ms,
            (unsigned long long)((done * dev->block_size) / 1024u * 1000u / elapsed_ms),
            per_read);
}

/* Lists the virtual `/volumes` directory: what is mounted, and where.
 *
 * It is synthesised from the mount table rather than read from a disk —
 * there is no filesystem behind `/volumes`, which is the point of it. A
 * directory that exists because the kernel says so needs no block,
 * no inode and no space, and cannot be inconsistent with what is
 * actually mounted. */
static void list_the_volumes(void) {
    uint32_t n = volumes_count();
    kprintf("volumes: %u mounted\n", n);
    for (uint32_t i = 0; i < n; i++) {
        kprintf("volumes:   %s -> %s%s\n", volumes_at(i),
                volumes_label(i)[0] != '\0' ? volumes_label(i) : "(no label)",
                volumes_readonly(i) ? " (read-only)" : "");
    }
}

/* Mounts everything the disk offers, each where its label says.
 *
 * **Before the single-filesystem path below**, because that one is the
 * fallback: a kernel told which device to use (`minikern.disk=`) or handed a
 * RAM disk by a test still mounts it by hand. Automount is what a machine
 * does when nobody told it anything. */
/* What `/boot/cmdline.txt` made of each of its words, said in the log. */
static void note_boot_option(void *self, enum bootopts_note what, const char *word, size_t len) {
    static const char *const said[] = {
        [BOOTOPTS_TAKEN] = "taken",
        [BOOTOPTS_NOT_OURS] = "ignored: only minikern. options are taken from this file",
        [BOOTOPTS_ALREADY] = "ignored: its key is on the command line already",
        [BOOTOPTS_MALFORMED] = "ignored: not a well-formed minikern. option",
    };
    (void)self;
    kprintf("cmdline.txt: %.*s: %s\n", (int)len, word, said[what]);
}

/* Options from `/boot/cmdline.txt`, appended to the command line.
 *
 * **Why.** The board's U-Boot passes fixed `bootargs` that nobody can change
 * without a serial cable, while the FAT boot partition can be written over
 * SFTP from the running system — so a file there is how an operator asks
 * the next boot for something (`minikern.xfs_repair=check`). Read after the
 * boot partition is mounted and **before any XFS volume is**, so that what
 * it asks of the mounts applies to the root; options consulted earlier in
 * the boot (`minikern.disk`, `minikern.uart`, …) are taken but too late to
 * matter. Untrusted input: `bootopts_merge` refuses any odd shape whole, and
 * a refusal is a log line, never a failed boot. */
static void take_the_boot_partitions_options(void) {
    static char merged[4096u + BOOTOPTS_FILE_MAX];
    uint8_t *bytes = NULL;
    uint32_t size = 0;
    int rc = xfsmount_read_file("/boot/cmdline.txt", BOOTOPTS_FILE_MAX, &bytes, &size);
    if (rc == KERR_NOENT || rc == KERR_NODEV) {
        return; /* no file, or no boot partition: nothing asked */
    }
    if (rc == KERR_OK) {
        rc = bootopts_merge(boot_cmdline, bytes, size, merged, sizeof merged, note_boot_option,
                            NULL);
        kfree(bytes);
    }
    if (rc != KERR_OK) {
        kprintf("cmdline.txt: refused whole (rc %d: larger than %u bytes, not one line of "
                "printable text, or too long to add); the command line is unchanged\n",
                rc, BOOTOPTS_FILE_MAX);
        return;
    }
    boot_cmdline = merged;
    kprintf("cmdline: now \"%s\"\n", boot_cmdline);
}

/* `minikern.xfs_repair`: what a boot mount does with a volume that asks
 * for repair, or with every volume (`kernel/xfsboot.h`). */
static void choose_the_boot_repair(void) {
    size_t len = 0;
    enum xfs_boot_repair mode = XFS_BOOT_REPAIR_AUTO;
    if (cmdline_value(boot_cmdline, "minikern.xfs_repair", &len) == NULL) {
        xfsboot_set_repair(mode);
        return;
    }
    if (cmdline_equals(boot_cmdline, "minikern.xfs_repair", "1")) {
        mode = XFS_BOOT_REPAIR_FORCE;
    } else if (cmdline_equals(boot_cmdline, "minikern.xfs_repair", "check")) {
        mode = XFS_BOOT_REPAIR_CHECK;
    } else if (cmdline_equals(boot_cmdline, "minikern.xfs_repair", "off") ||
               cmdline_equals(boot_cmdline, "minikern.xfs_repair", "0")) {
        mode = XFS_BOOT_REPAIR_OFF;
    } else {
        kprintf("xfs: minikern.xfs_repair takes 1, check or off; repairing only what is "
                "flagged\n");
    }
    xfsboot_set_repair(mode);
}

static void automount_the_disk(void) {
    volumes_set_busy_check(fdobjects_open_under); /* umount2's EBUSY */
    vfs_set_claim(volumes_xfs_claim);             /* an XFS volume under a vfs mount wins */
    (void)volumes_automount_boot();
    take_the_boot_partitions_options();
    choose_the_boot_repair();
    (void)volumes_automount_rest();
}

/* Whether two NUL-terminated strings are the same. The kernel has no libc
 * and this is the only place in this file that needs one. */
static bool same_text(const char *a, const char *b) {
    uint32_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
}

/* One step of the boot partition's self-test, named when it fails. */
static bool boot_step(bool ok, const char *what) {
    if (!ok) {
        kprintf("boot: %s FAILED\n", what);
    }
    return ok;
}

/* Counts a listing's entries, for the boot partition's self-test. */
static int count_entry(void *self, const struct xfs_dirent *e) {
    (void)e;
    (*(uint32_t *)self)++;
    return KERR_OK;
}

/* Whether a file holds exactly `want`. */
static bool holds(const char *path, const char *want, uint32_t len) {
    uint8_t *bytes = NULL;
    uint32_t size = 0;
    bool same = xfsmount_read_file(path, 4096u, &bytes, &size) == KERR_OK && size == len;
    for (uint32_t i = 0; same && i < len; i++) {
        same = bytes[i] == (uint8_t)want[i];
    }
    kfree(bytes);
    return same;
}

/* The FAT boot partition at `/boot`, through the calls a program's system
 * calls make: listed, written, read back, moved into a directory made for
 * it, refused across to the root filesystem, removed. `minikern.bootwrite`
 * runs it, on a disk whose first partition is FAT. */
static void run_boot_selftest(void) {
    static const char text[] = "written by minikern into its own boot partition\n";
    uint32_t mode = 0, nlink = 0, entries = 0;
    uint64_t size = 0;
    bool ok = boot_step(xfsmount_stat_full("/boot", &mode, &size, &nlink) == KERR_OK &&
                            (mode & 0170000u) == 0040000u, "/boot is a directory");
    ok = ok && boot_step(xfsmount_list("/boot", count_entry, &entries) == KERR_OK && entries > 0,
                         "/boot lists");
    ok = ok && boot_step(xfsmount_write_into("/boot", "fromkern.txt", text, sizeof text - 1u) ==
                             KERR_OK, "a file is written");
    ok = ok && boot_step(holds("/boot/fromkern.txt", text, sizeof text - 1u), "it reads back");
    ok = ok && boot_step(xfsmount_mkdir_p("/boot/efi/sub") == KERR_OK, "directories are made");
    ok = ok && boot_step(xfsmount_rename_path("/boot/fromkern.txt", "/boot/efi/sub/moved.txt") ==
                             KERR_OK, "it is moved into one");
    ok = ok && boot_step(holds("/boot/efi/sub/moved.txt", text, sizeof text - 1u),
                         "it reads back from there");
    ok = ok && boot_step(xfsmount_rename_path("/boot/efi/sub/moved.txt", "/moved.txt") ==
                             KERR_XDEV, "a move to the root filesystem is EXDEV");
    ok = ok && boot_step(xfsmount_unlink_path("/boot/efi/sub/moved.txt") == KERR_OK &&
                             xfsmount_stat_full("/boot/efi/sub/moved.txt", &mode, &size,
                                                &nlink) == KERR_NOENT, "it is removed");
    kprintf("boot: %u entries at /boot; %s\n", entries,
            ok ? "the boot partition is read and written at /boot" : "FAILED");
}

/* Trims every writable volume once (`minikern.autotrim`).
 *
 * **At boot, because there is nowhere else yet.** Linux leaves the periodic
 * trim to `fstrim.timer`; this kernel has no kernel threads to run one on,
 * and the timer's housekeeping runs where filesystem I/O cannot. A boot is
 * the natural point the kernel itself has, and `FITRIM` is there for a
 * system that stays up. Opt-in until deallocate has been verified on a
 * drive whose data nobody minds losing (ROADMAP §4). */
static void run_autotrim(void) {
    for (uint32_t i = 0; i < volumes_count(); i++) {
        uint64_t bytes = 0;
        int rc = volumes_readonly(i) ? KERR_ROFS
                                     : xfsmount_trim(volumes_at(i), 0, UINT64_MAX, 0, &bytes);
        if (rc == KERR_OK) {
            kprintf("trim: %s: %llu KiB discarded\n", volumes_at(i),
                    (unsigned long long)(bytes >> 10));
        } else {
            kprintf("trim: %s: not trimmed (rc %d)\n", volumes_at(i), rc);
        }
    }
}

/* Whether `path` holds exactly `len` bytes of `want`. */
static bool holds_large(const char *path, const uint8_t *want, uint32_t len) {
    uint8_t *bytes = NULL;
    uint32_t size = 0;
    bool same = xfsmount_read_file(path, len + 1u, &bytes, &size) == KERR_OK && size == len;
    for (uint32_t i = 0; same && i < len; i++) {
        same = bytes[i] == want[i];
    }
    kfree(bytes);
    return same;
}

/* A trim on the RAM disk, judged by the device (`minikern.trimtest`).
 *
 * A file written and removed leaves free space the filesystem once used;
 * the trim must reach the device for exactly the bytes it reports — the RAM
 * disk counts what it was told to discard — and a file kept must read back
 * whole, since a trim that discarded a live block would zero it. */
static uint8_t trim_payload[262144];

static void run_trim_selftest(void) {
    uint64_t before = ramdisk_discarded(), bytes = 0, none = 1, seen = 0;
    bool ok;
    for (uint32_t i = 0; i < sizeof trim_payload; i++) {
        trim_payload[i] = (uint8_t)(i * 13u + 5u);
    }
    ok = xfsmount_write_into("/", "trimgone", trim_payload, sizeof trim_payload) == KERR_OK &&
         xfsmount_write_into("/", "trimkeep", trim_payload, 65536u) == KERR_OK &&
         xfsmount_unlink_path("/trimgone") == KERR_OK;
    ok = ok && xfsmount_trim("/", 0, UINT64_MAX, 0, &bytes) == KERR_OK && bytes > 0;
    seen = (ramdisk_discarded() - before) * 512u;
    ok = ok && bytes == seen;
    ok = ok && holds_large("/trimkeep", trim_payload, 65536u);
    ok = ok && xfsmount_trim("/", 0, UINT64_MAX, (uint64_t)1 << 40, &none) == KERR_OK && none == 0;
    kprintf("trim: %llu bytes discarded, the device saw %llu; %s\n", (unsigned long long)bytes,
            (unsigned long long)seen, ok ? "the kept file reads back whole" : "FAILED");
}

/* Checks automount put each volume where its label says.
 *
 * **The decision, not the mounting.** That both filesystems mount is the
 * easy half and the old kernel managed it for one; what this asserts is
 * that the one labelled `ROOT` became `/` and the one labelled `DATA`
 * became `/volumes/DATA` — and, crucially, that a file on DATA is reachable
 * *only* through that path. A kernel that mounted both at `/` would pass a
 * test that merely counted mounts.
 *
 * `minikern.volumes` runs it. */
static void run_volumes_selftest(void) {
    /* Two XFS volumes, and the FAT boot partition when the disk has one. */
    bool ok = volumes_count() == 2u || volumes_count() == 3u;
    const char *root = NULL, *data = NULL;
    for (uint32_t i = 0; i < volumes_count(); i++) {
        root = same_text(volumes_label(i), "ROOT") ? volumes_at(i) : root;
        data = same_text(volumes_label(i), "DATA") ? volumes_at(i) : data;
    }
    kprintf("volumes: ROOT at %s, DATA at %s\n", root != NULL ? root : "(absent)",
            data != NULL ? data : "(absent)");
    ok = ok && root != NULL && same_text(root, "/");
    ok = ok && data != NULL && same_text(data, "/volumes/DATA");
    /* Each volume's own file, through its own path. The names differ per
     * volume, so reading one through the other's mount point cannot
     * accidentally succeed. */
    ok = ok && xfsmount_show_file("/onROOT") == KERR_OK;
    ok = ok && xfsmount_show_file("/volumes/DATA/onDATA") == KERR_OK;
    /* And the negative: DATA's file is not in the root filesystem. A test
     * without this would pass on a kernel that ignored mount points and
     * answered every path from one filesystem. */
    ok = ok && xfsmount_show_file("/onDATA") != KERR_OK;
    kprintf("volumes: %s\n", ok ? "every volume where its label says" : "FAILED");
}

static void bring_up_filesystem(void) {
    int rc;
    int32_t entries;
    /* `minikern.nomount`: the disk is attached and nothing on it is
     * mounted, so nothing can be written to it — which is what a benchmark
     * of the operator's drive needs (`test/hil/bench.py`). */
    if (cmdline_has(boot_cmdline, "minikern.nomount")) {
        kprintf("disk: attached, nothing mounted (minikern.nomount)\n");
        return;
    }
    automount_the_disk();
    if (disk_device() != NULL && !disk_has_root()) {
        list_the_volumes(); /* no root to attach: already said so */
        return;
    }
    rc = xfsmount_attach();
    if (rc == KERR_NODEV) {
        return; /* no disk: already said so */
    }
    if (rc != KERR_OK) {
        /* No paraphrase. The filesystem prints the precise reason it
         * refused — an unsupported feature bit, a dirty log, a bad magic —
         * and an earlier version of this line guessed a different reason
         * from the error code and printed "a dirty log" over the top of
         * "unsupported read-only features". Restating someone else's
         * diagnosis in your own words is how a log starts lying. */
        kprintf("xfs: not mounted (rc %d; the reason is above)\n", rc);
        return;
    }
    entries = xfsmount_list_root();
    if (entries < 0) {
        kprintf("xfs: mounted, but the root directory would not read (rc %d)\n", entries);
        return;
    }
    kprintf("xfs: mounted %s, %d entries in /\n",
            xfs_writable(xfsmount_fs()) ? "read-write" : "read-only", entries);
    if (xfs_quota_soft_exceeded(xfsmount_fs()) != 0) {
        /* **Reported, since it cannot be enforced.** A soft limit's grace
         * period needs a wall clock and this board has no real-time clock,
         * so the crossings are counted instead of timed — and a count
         * nobody prints is a count nobody reads. */
        kprintf("xfs: %u charge(s) went past a soft quota limit\n",
                xfs_quota_soft_exceeded(xfsmount_fs()));
    }
    /* **After** `xfsmount_attach`, because that is when the root
     * filesystem enters the table: listing before it would report every
     * volume except the one the machine is running from. */
    list_the_volumes();
    (void)xfsmount_show_file("/hello.txt");
    checksum_a_file();
}

/* Reads a whole file and prints its length and SHA-256.
 *
 * `minikern.sha=/path` — the point is the *whole* file. Listing a directory
 * proves the inode and its name; reading one block proves the first extent.
 * A file of a few megabytes is the first thing that needs the extent list
 * walked to its end, and a hash of it is a statement the operator can check
 * against the same file on another machine, which is a stronger claim than
 * "no error was reported".
 *
 * **A `+` in the path means a space.** A kernel command line is separated by
 * spaces, so a file whose name contains one cannot be written literally —
 * the option ends at the space and the path is silently truncated, which is
 * how `/2026-09-12 20-49-06.mp4` arrived here as `/2026-09-12`. The
 * substitution is the same convention a query string uses, and it is needed
 * precisely because a filename with a space in it is ordinary while a
 * command line that can carry one is not. */
static void checksum_a_file(void) {
    size_t len = 0;
    const char *path = cmdline_value(boot_cmdline, "minikern.sha", &len);
    static char name[128];
    uint8_t digest[32];
    uint64_t size = 0, took;
    int rc;
    if (path == NULL || len == 0 || len >= sizeof name) {
        return;
    }
    for (size_t i = 0; i < len; i++) {
        name[i] = path[i] == '+' ? ' ' : path[i];
    }
    name[len] = '\0';
    took = timer_ns();
    rc = xfsmount_hash_file(name, digest, &size);
    took = timer_ns() - took;
    if (rc != KERR_OK) {
        kprintf("xfs: %s could not be read (rc %d)\n", name, rc);
        return;
    }
    {
        char hex[65];
        sha256_format(digest, hex);
        kprintf("xfs: %s is %llu bytes, sha256 %s (read and hashed in %llu ms)\n", name, (unsigned long long)size, hex,
                (unsigned long long)(took / 1000000u));
    }
}

static void drive_a_pin(void);
static void read_a_pin(void);
static void report_pin_functions(void);
static void give_a_pin_away(void);
static void claim_pins(void);
static void loopback_pins(void);
static void dump_pin_registers(void);
static void set_a_padcfg(void);

/* ── the other harts ───────────────────────────────────────────────────────── */

/* How many secondaries have reached kernel code and said so. Written by
 * each of them and read by the boot hart, so it is `volatile`: the boot hart
 * spins on it, and a compiler that cached it in a register would spin for
 * ever. It is a count rather than a flag per hart because the question the
 * boot hart asks is "have they all arrived?". */
static volatile uint32_t harts_arrived;

/* Defined in start.S: the physical address a started hart arrives at. */
void _secondary_start(void);

/* Where a secondary hart begins its kernel life.
 *
 * Called from `_secondary_start` with the hart id the firmware gave it and
 * the boot hart's `satp` to adopt. Each hart does for itself exactly what
 * is its own — its trap vector and its translation — and nothing that is
 * shared, because the boot hart has already done that and doing it twice
 * would undo it.
 *
 * It parks in `wfi` afterwards. Running user threads on it needs one lock
 * around the kernel first (P3.2): this scheduler keeps `current` in a
 * single variable, and two harts in it at once would each believe they owned
 * the same thread. Starting the harts and then not using them is the honest
 * intermediate state — the bring-up is proved, and the lock is a separate
 * piece of work that can be tested on its own.
 */
void smp_secondary_main(uint64_t hart);
static void secondary_hart_loop(void);
static void report_hart_usage(void);
static void start_swap_if_asked(void);
static void swap_selftest(void);
static void report_swap(void);

/* A secondary hart's bring-up, at the kernel's own address.
 *
 * `start.S` has already adopted the kernel's table and jumped to the linked
 * address, so everything here — the trap vector above all — is set at the
 * address the kernel actually runs at. A vector set while running at the
 * load address would be a low address, and every trap would re-enter the
 * kernel there. */
void smp_secondary_main(uint64_t hart) {
    smp_set_this_hart(hart);
    fp_enable();
    trap_init_cpu();
    timer_init_cpu();
    plic_this_hart_takes_externals(hart);
    sched_hart_unparked();
    smp_secondary_arrived(hart);
    __atomic_add_fetch(&harts_arrived, 1u, __ATOMIC_SEQ_CST);
    secondary_hart_loop();
}

/* What a secondary hart does for the rest of the machine's life: run
 * threads whenever there is a process, and wait when there is not.
 *
 * It waits with interrupts **on** around `wfi`, because the thing that will
 * give it work happens on another hart and the only event that reaches this
 * one is its own timer tick. A `wfi` with interrupts off on a hart with
 * nothing pending is a hart that never wakes up. */
static void secondary_hart_loop(void) {
    for (;;) {
        struct uproc *p;
        while (!sched_wants_harts()) {
            trap_wait_for_interrupt();
        }
        /* Checked again, and for NULL: the process may have ended between
         * the wait and here. Joining a process that is gone would adopt a
         * page table that is being freed. */
        p = uspace_current();
        if (p != NULL) {
            uspace_join(p);
        }
    }
}

/* Starts the other harts and waits for them, with a bound.
 *
 * The bound matters: a hart the firmware accepted and that then never
 * arrives would hang the boot here, and "one core fewer" is a better
 * outcome than a machine that does not boot. What it waits on is the harts'
 * own report rather than the firmware's acceptance — `sbi_hart_start`
 * returning 0 means the request was taken, not that the hart ran.
 */
static void bring_up_other_harts(uint64_t dtb, uint64_t boot_hart) {
    struct fdt fdt;
    uint64_t satp;
    uint32_t want, waited;
    if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
        return;
    }
    if (smp_enumerate(&fdt, boot_hart) != KERR_OK) {
        kprintf("smp: no cpus node, so this is a one-hart machine\n");
        return;
    }
    kprintf("smp: %u harts in the tree, booted on %llu\n", smp_hart_count(),
            (unsigned long long)boot_hart);
    for (uint32_t i = 0; i < smp_hart_count(); i++) {
        const struct smp_hart *h = smp_hart(i);
        kprintf("smp:   hart %llu %s%s\n", (unsigned long long)h->id,
                h->id == boot_hart ? "is this one" : h->has_sv39 ? "can be started" : "has no usable MMU",
                h->has_sv39 ? "" : " (skipped)");
    }
    if (cmdline_has(boot_cmdline, "minikern.smp=off")) {
        kprintf("smp: left the other harts alone (minikern.smp=off)\n");
        return;
    }
    __asm__ volatile("csrr %0, satp" : "=r"(satp));
    /* **A physical entry point, because the firmware starts a hart with
     * translation off.** `&_secondary_start` reads as the kernel's own high
     * address now that this runs after the jump, and handing SBI that
     * address starts a hart at a number it cannot fetch from: all three
     * were started and none arrived — "0 of 3 started harts reached the
     * kernel", with nothing to say why, because the hart died before it
     * could reach a console. */
    want = smp_start_others(mmu_virt_to_phys((const void *)_secondary_start), satp);
    /* Bounded, because a hart the firmware accepted and that then never
     * arrives must cost one core rather than the whole boot. */
    for (waited = 0; harts_arrived < want && waited < 50000000u; waited++) {
    }
    kprintf("smp: %u of %u started harts reached the kernel, %u running in total\n",
            harts_arrived, want, smp_running_count());
    /* **The miss counter, said out loud.** `smp_hart_misses` existed and
     * nothing ever called it — so the one number that says whether a hart
     * failed to find its own index, and silently became hart 0, was being
     * kept and never read. It is also the check on the id-to-index table
     * that replaced the scan: a wrong table shows up here and nowhere
     * else, because every other symptom of it is a hart doing another
     * hart's work. */
    if (smp_hart_misses() != 0u) {
        kprintf("smp: **%u hart(s) could not find their own index**\n", smp_hart_misses());
    }
}

/* Everything the kernel noticed that it should not have.
 *
 * **Called after a program has run, which it was not.** This block used to
 * sit at the end of hart startup — before any program existed — so every
 * counter in it was printed as zero in every run, including the ones added
 * while hunting the four-hart race. `ROADMAP.md` §0 said those detectors
 * "all read zero in the failing runs", and they did: they were read before
 * the run. A detector reported at the wrong moment is worse than no
 * detector, because it is evidence of the wrong thing.
 *
 * `trap:` is printed unconditionally, because "one hart inside the kernel"
 * is the assumption every other argument in this kernel rests on and a
 * number nobody has ever seen is not a measurement. */
/* Defined below, beside the other reporting. */
static void report_lock_contention(void);
static void report_the_buses(uint64_t dtb);
static void report_the_network_after_everything(void);
/* Says whether `me()` was a load or a scan for the whole of this boot.
 *
 * **Reported because the counter existed and nothing read it.** The hart
 * index has had a direct-mapped table for as long as it has had the scan it
 * replaced, and `smp_index_misses` was already counting the case where a
 * hart cannot identify itself — but no caller printed either number, so the
 * tree carried an instrument that could not be consulted. A counter nobody
 * reads is indistinguishable from a counter that reads zero, and this
 * project has paid for that distinction twice already: once for detectors
 * printed before the run they measured, once for a diagnostic the ordinary
 * case flooded.
 *
 * Both are expected to be zero, and they fail differently. A scan means the
 * fast path exists and is not being taken, which costs time; a miss means a
 * hart could not identify itself at all, which means two harts sharing one
 * scheduler's state and is a correctness bug.
 */
/* Says whether any process wrote a mapping into the kernel's own tables.
 *
 * **The invariant is zero**, and until the kernel moves to the top half it
 * is an invariant that can be violated: `share_kernel_mappings` lends a
 * process the kernel's level-1 table for a gigapage the kernel has mappings
 * in, and `pgtable_map` cannot tell a borrowed table from its own. One
 * displaced device entry cost a session — the thermal sampler faulting on
 * the housekeeping beat, reported as a fault in user code, for a window
 * whose entry a process's text had taken.
 *
 * Reported on every boot, so that the next occurrence is this line rather
 * than a fault somewhere unrelated. It is the cheap general instrument this
 * project keeps relearning the value of. */
static void report_borrowed_table_writes(void) {
    uint32_t n = pgtable_writes_into_borrowed();
    if (n == 0u) {
        kprintf("pgtable: no process wrote into the kernel's tables\n");
        return;
    }
    kprintf("pgtable: **%u mapping(s) went into the kernel's own tables**, first at %016llx\n", n,
            (unsigned long long)pgtable_first_borrowed_va());
}

/* The same check from the housekeeping beat, said once.
 *
 * **Because the boot's last line is not reached by a run that hangs**, and a
 * run that hangs is the one worth measuring. The beat keeps going — the board
 * was still answering pings while the case under investigation sat stuck — so
 * this is the one place that reports in both outcomes. One `if` on a
 * once-a-second hook. */
static void watch_for_borrowed_writes_from_beat(void) {
    static bool said;
    if (!said && pgtable_writes_into_borrowed() != 0u) {
        said = true;
        report_borrowed_table_writes();
    }
}

static void report_the_hart_index(void) {
    uint32_t scans = smp_index_scans();
    uint32_t misses = smp_hart_misses();
    kprintf("smp: hart index %s (%u scans, %u unidentified)\n",
            scans == 0u && misses == 0u ? "is a load" : "FELL BACK", scans, misses);
}

static void report_the_thermal_range(void);

static void report_detectors(void) {
    /* `trap:` counts traps in flight rather than harts holding the lock —
     * a trap that yields is still counted until it is resumed, so more than
     * four is ordinary on a four-hart machine and the number is here for
     * scale rather than as an assertion. The allocator's collision count is
     * the real test: it is taken at the one place a lost update costs a
     * frame with two owners. */
    kprintf("trap: %u traps in flight at most, %u frames handed out twice,"
            " %u allocator collisions\n",
            trap_most_harts_inside(), pmm_double_allocations(mem_frames()),
            mem_allocator_collisions());
    {
        uint64_t taken = 0, given = 0;
        mem_heap_traffic(&taken, &given);
        kprintf("mem: the kernel heap took %llu pages and gave back %llu\n",
                (unsigned long long)taken, (unsigned long long)given);
    }
    if (uspace_unrecorded_regions() != 0) {
        kprintf("uspace: **%u mappings the address-space record could not hold**\n",
                uspace_unrecorded_regions());
    }
    if (uspace_misplaced_mappings() != 0) {
        kprintf("uspace: **%u mappings were placed on a range already taken**\n",
                uspace_misplaced_mappings());
    }
    if (uspace_fixed_over_live() != 0) {
        kprintf("uspace: **%u live pages were replaced by a fixed mapping**\n",
                uspace_fixed_over_live());
    }
    if (klock_breaches() != 0) {
        kprintf("klock: **the kernel lock was not exclusive %u times**\n", klock_breaches());
    }
    report_lock_contention();
    {
        uint64_t taken = 0, inline_zeroed = 0;
        uspace_zeroed_blocks(&taken, &inline_zeroed);
        kprintf("uspace: %llu huge pages from the zeroed pool, %llu zeroed in the fault\n",
                (unsigned long long)taken, (unsigned long long)inline_zeroed);
    }
    {
        uint64_t interrupts = 0, waited = 0;
        jh7110_uart_queue_stats(&interrupts, &waited);
        kprintf("uart: %llu transmit interrupts; %llu bytes sent while the ring was full\n",
                (unsigned long long)interrupts, (unsigned long long)waited);
    }
    report_the_network_after_everything();
    if (uspace_backed_twice() != 0) {
        kprintf("uspace: **%u pages were backed twice** by two harts at once\n",
                uspace_backed_twice());
    }
    if (uspace_replaced_pages() != 0) {
        kprintf("uspace: **%u live pages replaced by an unfixed mapping**\n",
                uspace_replaced_pages());
    }
    if (uspace_dirty_frames() != 0) {
        kprintf("uspace: **%u frames were not zero after being zeroed**\n",
                uspace_dirty_frames());
    }
    if (uspace_impossible_frames() != 0) {
        kprintf("uspace: **%u frames returned to user mode with a kernel pc or sp**\n",
                uspace_impossible_frames());
    }
    if (uspace_stale_records() != 0) {
        kprintf("uspace: **%u pages mapped at an address the record called free**\n",
                uspace_stale_records());
    }
    if (trap_mismatched_entries() != 0) {
        kprintf("trap: **%llu traps entered by the wrong path** (sscratch armed in the kernel)\n",
                (unsigned long long)trap_mismatched_entries());
    }
    if (sched_bad_resumes() != 0) {
        kprintf("sched: **%u threads could not be resumed on their own stack**\n",
                sched_bad_resumes());
    }
    if (sched_spawn_failures() != 0 || sched_stack_overflows() != 0 ||
        sched_slot_aliases() != 0) {
        kprintf("sched: %u threads refused, %u stacks overflowed, %u slots aliased\n",
                sched_spawn_failures(), sched_stack_overflows(), sched_slot_aliases());
    }
    if (smp_hart_misses() != 0) {
        kprintf("smp: **%u harts failed to identify themselves** and shared hart 0's state\n",
                smp_hart_misses());
    }
}

/* The network: the device, the stack, and a lease.
 *
 * `minikern.net=off` leaves it down. Otherwise the device is found in the
 * tree, the stack is given its hardware address, and DHCP runs — and the
 * kernel waits for the lease, because almost everything a network is for
 * needs an address first and a kernel that carried on would report "no
 * address" for a lease that arrived a millisecond later.
 *
 * The frames arrive two ways on purpose: the device's interrupt, and the
 * tick. An interrupt-only driver loses whatever arrived while it was not
 * looking, which on this transport is possible because the device may
 * coalesce — the ARM project's EMAC had to be re-kicked for the same
 * reason. */
static void on_net_interrupt(void *self) {
    (void)self;
    virtio_net_poll(knet_interface());
}

/* The UART as the terminal's input port.
 *
 * A port rather than a direct call, because `kernel/tty.c` must not name a
 * UART: the hexagon rule is what let the whole input side be written and
 * tested before a byte of it ran on a board. */
static int32_t console_input_read(void *self, void *buf, uint32_t n) {
    int byte;
    (void)self;
    if (n == 0) {
        return 0;
    }
    /* **Whichever console this kernel is actually using.** With
     * `minikern.uart=sbi` the kernel never takes the UART over, so reading
     * its registers reads an uninitialised device and returns nothing for
     * ever — which presented as a terminal that blocked correctly and never
     * saw a keystroke. The driver reports -1 when it has no device, so
     * asking it first and falling back to the firmware covers both consoles
     * without the board needing to say which it is. */
    byte = jh7110_uart_getc();
    if (byte < 0) {
        byte = sbi_console_getchar();
    }
    if (byte < 0) {
        return 0; /* nothing waiting, which is not an error */
    }
    *(uint8_t *)buf = (uint8_t)byte;
    return 1;
}

static int console_input_ready(void *self) {
    (void)self;
    return 0; /* polled: readiness is whatever the next read finds */
}

/* The terminal, driven from the housekeeping beat.
 *
 * The same mechanism the polled network uses, for the same reason: there is
 * no interrupt wired from the UART yet. A 10 ms beat is well inside a
 * typist's tolerance and would be visible on a paste, which is why the poll
 * drains everything waiting rather than one byte a beat. */
static void poll_tty_from_beat(void) {
    ktty_poll();
}

/* Which device the stack is running over. The poll differs, so the tick
 * hook has to know — and a hook that polled the wrong one would leave every
 * received frame in a ring nobody reads, which looks exactly like a network
 * that is not answering. */
static bool net_over_gmac;

/* The GMAC raised its receive interrupt: acknowledge at the device and drain
 * the ring into the stack. */
static void on_gmac_interrupt(void *self) {
    (void)self;
    (void)dwmac_handle_interrupt();
}

/* What the controller saw while DHCP went unanswered: frames out and in say
 * whether the request left and whether anything at all came back. */
static void report_no_address(void) {
    uint64_t sent = 0, got = 0, dropped = 0;
    if (!net_over_gmac) {
        return;
    }
    dwmac_counters(&sent, &got, &dropped);
    kprintf("net: the GMAC sent %llu frames, received %llu, dropped %llu\n",
            (unsigned long long)sent, (unsigned long long)got, (unsigned long long)dropped);
    dwmac_report();
    dwmac_dump_bringup();
}

static void poll_net_from_tick(void) {
    if (net_over_gmac) {
        (void)dwmac_poll();
        (void)dwmac_second_poll();
        return;
    }
    virtio_net_poll(knet_interface());
}

/* **What the big kernel lock costs**, which is the question its roadmap
 * entry poses: it says splitting the lock "should wait until something is
 * actually measured to be blocked on it", and nothing had ever measured it.
 *
 * The share of acquisitions that waited says how often four harts wanted the
 * kernel at once; the average and worst waits say whether that mattered. The
 * two are reported together because either alone is misleading — a kernel
 * where every acquisition waits twenty cycles is not blocked on its lock,
 * and one where a thousandth of them wait a millisecond is. */
/* The network's counters **after the programs have run**, which is the only
 * moment they answer anything.
 *
 * They were already reported — at the end of bringing the interface up, when
 * the only traffic that had happened was the DHCP exchange. So a question
 * like "did the resolver's query get an answer" read the counts from before
 * the resolver existed, and this file has now paid for the same mistake
 * three times in one session: a detector read at the wrong moment is not a
 * weak instrument, it is a misleading one. The moment a number is taken is
 * part of the number. */
static void report_the_network_after_everything(void) {
    struct netif *nif = knet_interface();
    if (nif == NULL || nif->ip == 0) {
        return;
    }
    kprintf("net: at the end of boot: rx %u tx %u; irq %llu dispatched, %llu unclaimed\n",
            nif->stats.rx_frames, nif->stats.tx_frames, (unsigned long long)irq_count(),
            (unsigned long long)irq_spurious());
    if (net_over_gmac) {
        uint64_t sent = 0, received = 0, dropped = 0;
        dwmac_counters(&sent, &received, &dropped);
        kprintf("net: the GMAC sent %llu, received %llu, dropped %llu\n",
                (unsigned long long)sent, (unsigned long long)received,
                (unsigned long long)dropped);
    }
    knet_report_counters();
}

/* The longest hold, said in words: a syscall tag is its number plus
 * `KLOCK_TAG_SYSCALL`; an interrupt's is `scause`, with the PLIC source in
 * bits 32 and up for an external one. */
static void report_the_longest_hold(uint64_t caller, uint64_t tag) {
    if ((tag >> 63) != 0u) {
        kprintf("klock: the longest hold was taken at %016llx, in interrupt cause %llu, source %llu\n",
                (unsigned long long)caller, (unsigned long long)(tag & 0xffffu),
                (unsigned long long)((tag >> 32) & 0x7fffffffu));
        return;
    }
    kprintf("klock: the longest hold was taken at %016llx, doing %llu\n", (unsigned long long)caller,
            (unsigned long long)tag);
}

/* The longest hold since the loaded program started, apart from boot's. */
static void report_the_programs_longest_hold(void) {
    uint64_t cycles = 0, caller = 0, tag = 0;
    klock_worst_since_mark(&cycles, &caller, &tag);
    kprintf("klock: during the program the longest hold was %llu us at 1 GHz\n",
            (unsigned long long)(cycles / 1000u));
    report_the_longest_hold(caller, tag);
}

static void report_lock_contention(void) {
    uint64_t acquires = 0, waited = 0, cycles = 0, worst = 0;
    klock_contention(&acquires, &waited, &cycles, &worst);
    if (acquires == 0u) {
        return;
    }
    /* Per mille rather than per cent: on a workload that is not syscall-bound
     * the share rounds to zero as a percentage, and "0%" and "nothing
     * measured" must not read the same. */
    kprintf("klock: %llu acquisitions, %llu waited (%llu per mille)\n",
            (unsigned long long)acquires, (unsigned long long)waited,
            (unsigned long long)(waited * 1000u / acquires));
    if (waited != 0u) {
        kprintf("klock: %llu cycles waiting, %llu average, %llu worst (%llu us at 1 GHz)\n",
                (unsigned long long)cycles, (unsigned long long)(cycles / waited),
                (unsigned long long)worst, (unsigned long long)(worst / 1000u));
    }
    {
        /* **The holder's side**, which is what makes the wait actionable: a
         * hart cannot wait longer than somebody else held. */
        uint64_t total = 0, worst_held = 0;
        klock_held_times(&total, &worst_held);
        kprintf("klock: held %llu cycles total, %llu average, %llu worst (%llu us at 1 GHz)\n",
                (unsigned long long)total, (unsigned long long)(total / acquires),
                (unsigned long long)worst_held, (unsigned long long)(worst_held / 1000u));
        report_the_longest_hold(klock_worst_caller(), klock_worst_tag());
        report_the_programs_longest_hold();
    }
}

/* What the board's tree says about the buses this kernel has no driver for.
 *
 * **Measured before a line of driver code is written.** This tree has
 * already cost three wrong guesses that each took a board run: the SD
 * controller was documented as Cadence SDHCI and is a DesignWare MSHC, the
 * GMAC's generation had to be read from a version register, and the GMAC's
 * interrupt is in `interrupts-extended` rather than `interrupts`. A
 * compatible string guessed from the SoC's documentation is a guess; the one
 * in the tree is a fact. */
static void report_one_bus(const struct fdt *fdt, const char *compat) {
    char path[96];
    for (uint32_t i = 0; i < 8u; i++) {
        phys_t base = 0;
        uint64_t size = 0;
        struct fdt_prop p;
        uint64_t irq = 0;
        if (fdt_find_compatible_nth(fdt, compat, i, path, sizeof path) != KERR_OK) {
            return;
        }
        (void)fdt_device_reg(fdt, path, 0, &base, &size);
        if (fdt_get_prop(fdt, path, "interrupts", &p) == KERR_OK) {
            (void)fdt_prop_cells(&p, 0, 1, &irq);
        } else if (fdt_get_prop(fdt, path, "interrupts-extended", &p) == KERR_OK) {
            (void)fdt_prop_cells(&p, 1, 1, &irq);
        }
        kprintf("bus: %s at %016llx (%llu bytes), irq %llu, \"%s\"\n", path,
                (unsigned long long)base, (unsigned long long)size, (unsigned long long)irq,
                compat);
    }
}

static void report_the_buses(uint64_t dtb) {
    /* Every spelling worth trying for the five the roadmap names, SoC-specific
     * first because that is what a vendor tree carries. */
    static const char *const want[] = {
        "starfive,jh7110-spi",  "snps,dw-apb-ssi",       "arm,pl022",
        "starfive,jh7110-i2c",  "snps,designware-i2c",   "starfive,jh7110-pwm",
        "opencores,pwm",        "starfive,pwm0",         "starfive,jh7110-rtc",
        "starfive,jh7110-wdt",  "starfive,wdt",          "snps,dw-wdt",
        "starfive,jh7110-temp", "starfive,jh7110-pwmdac",
    };
    struct fdt fdt;
    if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
        return;
    }
    for (uint32_t i = 0; i < sizeof want / sizeof want[0]; i++) {
        report_one_bus(&fdt, want[i]);
    }
    kprintf("bus: that is every spelling asked about\n");
}

/* ── the buses: SPI, I2C, PWM and the watchdog ──────────────────────────── */

/* Brings up one of each and proves it, in the only way available on a board
 * with nothing wired to its header.
 *
 * **Each check is something that cannot pass if the driver is wrong.** A
 * driver that maps the wrong window, or whose block is unclocked, reads
 * zeroes — so every one of these reads a value that is *not* zero and not
 * constant:
 *
 *   - SPI reports the PrimeCell identifier, which must be ARM's 0x41 and
 *     part 0x022, and then sends a byte through **internal loopback** and
 *     gets it back. The GMAC was proved the same way before a cable existed.
 *   - I2C reports its DesignWare component type, which is the ASCII
 *     "DW" signature every one of these blocks carries.
 *   - PWM and the watchdog are read **twice** with their counters running:
 *     a value that has moved is a block that is clocked, and nothing else
 *     demonstrates that without an instrument on a pin.
 *
 * The watchdog's reset is never armed (`wdt_jh7110.h` says why). */
static void prove_the_spi(const struct fdt *fdt) {
    struct spi_pl022 bus;
    uint8_t back = 0;
    if (spi_pl022_init(&bus, fdt, "/soc/spi@10060000") != KERR_OK) {
        kprintf("spi: /soc/spi@10060000 did not bind\n");
        return;
    }
    {
        uint32_t id = spi_pl022_part(&bus);
        /* The low twelve bits are the part number and the next eight the
         * designer. Printed whole so that a wrong answer is diagnosable
         * rather than just a failure. */
        kprintf("spi: PrimeCell id %08x (part %03x, designer %02x)\n", id, id & 0xfffu,
                (id >> 12) & 0xffu);
        if ((id & 0xfffu) != 0x022u) {
            kprintf("spi: **not a PL022 at that address**\n");
            return;
        }
    }
    if (spi_pl022_configure(&bus, 1000000u, true) != KERR_OK) {
        return;
    }
    if (spi_pl022_transfer(&bus, 0xa5u, &back) == KERR_OK) {
        kprintf("spi: loopback sent a5, received %02x%s\n", back,
                back == 0xa5u ? " — the data path works" : " — **wrong byte**");
    } else {
        kprintf("spi: **the transfer timed out**\n");
    }
}

static void prove_the_i2c(const struct fdt *fdt) {
    struct i2c_dw bus;
    if (i2c_dw_init(&bus, fdt, "/soc/i2c@10030000") != KERR_OK) {
        kprintf("i2c: /soc/i2c@10030000 did not bind\n");
        return;
    }
    /* `0x44570140` is "DW" and a version: the signature every DesignWare I2C
     * carries, and the thing that says this is the right register map. */
    kprintf("i2c: component type %08x, version %08x\n", i2c_dw_component_type(&bus),
            i2c_dw_component_version(&bus));
}

static void prove_a_counter_moves(const char *what, uint32_t first, uint32_t second) {
    kprintf("%s: counter %u then %u%s\n", what, first, second,
            first != second ? " — it is clocked and running" : " — **it did not move**");
}

static void prove_the_pwm(const struct fdt *fdt) {
    struct pwm_jh7110 pwm;
    uint32_t first, second;
    if (pwm_jh7110_init(&pwm, fdt, "/soc/pwm@120d0000") != KERR_OK) {
        kprintf("pwm: /soc/pwm@120d0000 did not bind\n");
        return;
    }
    /* A long period so that two reads fall inside one cycle rather than
     * aliasing to the same value by landing a whole period apart. */
    if (pwm_jh7110_start(&pwm, 0, 0x00ffffffu, 0x00800000u) != KERR_OK) {
        return;
    }
    first = pwm_jh7110_counter(&pwm, 0);
    for (volatile uint32_t i = 0; i < 20000u; i++) {
    }
    second = pwm_jh7110_counter(&pwm, 0);
    prove_a_counter_moves("pwm", first, second);
    (void)pwm_jh7110_stop(&pwm, 0);
}

/* ── the board's jack: the PWM-DAC (plan E3.1) ───────────────────────────── */

#define PWMDAC_NODE "/soc/pwmdac@100b0000"
#define PWMDAC_FIFO_MAX 4096u /* far past any FIFO: a full flag that never comes is said */
#define PWMDAC_TONE_NS 2000000000ull

/* One cycle of 1 kHz at 48 kHz, amplitude 8000 of 32767 (about -12 dBFS). */
static const int16_t pwmdac_sine[48] = {0, 1044, 2071, 3061, 4000, 4870, 5657, 6347, 6928, 7391, 7727, 7932, 8000, 7932, 7727, 7391, 6928, 6347, 5657, 4870, 4000, 3061, 2071, 1044, 0, -1044, -2071, -3061, -4000, -4870, -5657, -6347, -6928, -7391, -7727, -7932, -8000, -7932, -7727, -7391, -6928, -6347, -5657, -4870, -4000, -3061, -2071, -1044};

static uint32_t pwmdac_pair(uint32_t i) {
    uint16_t s = (uint16_t)pwmdac_sine[i % 48u];
    return (uint32_t)s | (uint32_t)s << 16;
}

/* How many words the FIFO takes from empty before it says full, just after a
 * start: stopped, it takes none (writes are dropped), and running it drains
 * one word in 20.8 us, far slower than these writes. */
static uint32_t pwmdac_fifo_depth(void) {
    uint32_t n = 0;
    (void)pwmdac_jh7110_start(2);
    kprintf("pwmdac: at 16 kHz CTRL reads %08x (Linux's: 00004029)\n", pwmdac_jh7110_ctrl());
    (void)pwmdac_jh7110_start(0);
    kprintf("pwmdac: at 48 kHz CTRL reads %08x (Linux's: 00004009), the core clock's word %08x\n",
            pwmdac_jh7110_ctrl(), pwmdac_jh7110_core_clock_word());
    while (!pwmdac_jh7110_full() && n < PWMDAC_FIFO_MAX) {
        pwmdac_jh7110_put(pwmdac_pair(n));
        n++;
    }
    pwmdac_jh7110_stop();
    return n;
}

/* A 1 kHz tone for two seconds at 48 kHz, fed by the CPU whenever the FIFO has
 * room: the words it took in that time are the rate it really runs at. */
static uint64_t pwmdac_play_the_tone(uint32_t *underruns) {
    uint64_t words = 0, from = timer_ns();
    *underruns = 0;
    (void)pwmdac_jh7110_start(0);
    while (timer_ns() - from < PWMDAC_TONE_NS) {
        if (pwmdac_jh7110_empty()) {
            (*underruns)++;
        }
        while (!pwmdac_jh7110_full()) {
            pwmdac_jh7110_put(pwmdac_pair((uint32_t)words++));
        }
    }
    pwmdac_jh7110_stop();
    return words;
}

/* The DMA part's memory: the list at the start, the probe's two 64-byte
 * pieces, then the ring of four 20 ms periods (twenty whole cycles each, so
 * the tone joins up). */
#define PWMDAC_PERIODS 4u
#define PWMDAC_PERIOD_FRAMES 960u
#define PWMDAC_PROBE_FROM 1024u
#define PWMDAC_PROBE_TO 2048u
#define PWMDAC_RING_AT 4096u
#define PWMDAC_PROBE_WORDS 8u

/* The controller's "target stays" bit, proved on memory before a device is
 * pointed at: eight words copied into one place leave the last of them in the
 * first word and the other seven untouched. */
static bool pwmdac_target_stays(const struct dma_mem *m) {
    uint64_t *from = (uint64_t *)((uint8_t *)m->cpu + PWMDAC_PROBE_FROM);
    volatile uint64_t *to = (uint64_t *)((uint8_t *)m->cpu + PWMDAC_PROBE_TO);
    bool rest_untouched = true;
    for (uint32_t i = 0; i < PWMDAC_PROBE_WORDS; i++) {
        from[i] = 0x5a5a000000000001ull + i;
        to[i] = 0;
    }
    dma_publish();
    if (dmac_copy_into_one_place(dma_address(m, PWMDAC_PROBE_TO), dma_address(m, PWMDAC_PROBE_FROM),
                                 PWMDAC_PROBE_WORDS * 8u) != KERR_OK) {
        return false;
    }
    for (uint32_t i = 1; i < PWMDAC_PROBE_WORDS; i++) {
        rest_untouched = rest_untouched && to[i] == 0;
    }
    kprintf("pwmdac: the copy into one place left %llx there%s\n", (unsigned long long)to[0],
            rest_untouched ? " and nothing past it" : ", **and wrote past it**");
    return rest_untouched && to[0] == from[PWMDAC_PROBE_WORDS - 1u];
}

/* The tone into the ring, and the ring described for the controller. */
static void pwmdac_lay_out_the_ring(const struct dma_mem *m, struct dmac_ring *r) {
    uint32_t *pairs = (uint32_t *)((uint8_t *)m->cpu + PWMDAC_RING_AT);
    for (uint32_t i = 0; i < PWMDAC_PERIODS * PWMDAC_PERIOD_FRAMES; i++) {
        pairs[i] = pwmdac_pair(i);
    }
    *r = (struct dmac_ring){
        .items = m->cpu,
        .items_at = dma_address(m, 0),
        .buffer_at = dma_address(m, PWMDAC_RING_AT),
        .periods = PWMDAC_PERIODS,
        .period_bytes = PWMDAC_PERIOD_FRAMES * 4u,
        .device = pwmdac_jh7110_fifo(),
        .request = pwmdac_jh7110_request(),
    };
    dma_publish();
}

/* The ring ended as /dev/pcm0 ends it, with the time it took: marked the last
 * everywhere, then waited for (100 ms at most, at boot), the DAC stopped only
 * when the ring did. */
static int pwmdac_wind_the_ring_down(void) {
    const uint64_t from = timer_ns();
    int rc;
    dmac_ring_wind_down();
    while (dmac_ring_running() && timer_ns() - from < 100000000ull) {
    }
    kprintf("pwmdac: the ring %s by itself in %llu us\n", dmac_ring_running() ? "had not ended" : "ended",
            (unsigned long long)((timer_ns() - from) / 1000u));
    rc = dmac_ring_stop();
    if (rc == KERR_OK) {
        pwmdac_jh7110_stop();
    }
    return rc;
}

#define PWMDAC_LOOKS 4u
static uint32_t pwmdac_offsets[PWMDAC_LOOKS]; /* where it read, 1 ms apart, in the first lap */

/* Two seconds of the ring into the jack, counting the periods the controller
 * says it finished (at 48 kHz, 100), and noting where it reads early on: the
 * position the sound server will be given must move. */
static int pwmdac_play_by_dma(const struct dmac_ring *r, uint32_t *periods) {
    uint64_t from;
    uint32_t done = 0, looked = 0;
    int rc = pwmdac_jh7110_start(0);
    rc = rc != KERR_OK ? rc : dmac_ring_start(r);
    *periods = 0;
    if (rc != KERR_OK) {
        pwmdac_jh7110_stop();
        return rc;
    }
    from = timer_ns();
    while (rc == KERR_OK && timer_ns() - from < PWMDAC_TONE_NS) {
        rc = dmac_ring_serve(&done);
        *periods += done;
        if (looked < PWMDAC_LOOKS && timer_ns() - from >= (looked + 1u) * 1000000ull) {
            pwmdac_offsets[looked++] = dmac_ring_offset();
        }
    }
    if (pwmdac_wind_the_ring_down() != KERR_OK && rc == KERR_OK) {
        rc = KERR_TIMEDOUT;
    }
    return rc;
}

/* The jack fed by the DMA controller, as it will be in use: the probe first,
 * and only when it holds is the ring pointed at the FIFO. */
static void prove_the_pwmdac_by_dma(const struct fdt *fdt) {
    struct dma_mem m = {0};
    const struct dma_request want = {.name = "pwmdac_test", .bytes = PWMDAC_RING_AT +
        PWMDAC_PERIODS * PWMDAC_PERIOD_FRAMES * 4u, .one_run = true, .snoops = true};
    struct dmac_ring r;
    uint32_t periods = 0;
    int rc = dmac_init(fdt);
    rc = rc != KERR_OK ? rc : dma_alloc(&want, &m);
    if (rc != KERR_OK || !pwmdac_target_stays(&m)) {
        kprintf("pwmdac: no DMA test (rc %d)\n", rc);
        dma_free(&m);
        return;
    }
    pwmdac_lay_out_the_ring(&m, &r);
    rc = pwmdac_play_by_dma(&r, &periods);
    kprintf("pwmdac: by DMA on request %u, 2 s played %u periods of %u frames: %u frames a second "
            "(rc %d, status %x)\n", r.request, periods, PWMDAC_PERIOD_FRAMES,
            periods * PWMDAC_PERIOD_FRAMES / 2u, rc, dmac_ring_status());
    kprintf("pwmdac: it read at %u, %u, %u, %u bytes 1 ms apart; %u finished items were found invalid\n",
            pwmdac_offsets[0], pwmdac_offsets[1], pwmdac_offsets[2], pwmdac_offsets[3],
            dmac_ring_found_cleared());
    if (rc != KERR_TIMEDOUT) {
        dma_free(&m);
    }
}

/* `minikern.pwmdactest`: the jack's driver end to end — clocks, pins, the
 * FIFO's depth, a tone fed by the CPU whose measured rate must be 48 kHz, then
 * the same by DMA. Whether it is heard is for a person at the board. */
static void prove_the_pwmdac(const struct fdt *fdt) {
    uint32_t depth, underruns;
    uint64_t words;
    int rc = pwmdac_jh7110_init(fdt, PWMDAC_NODE);
    if (rc != KERR_OK) {
        kprintf("pwmdac: %s did not come up (rc %d)\n", PWMDAC_NODE, rc);
        return;
    }
    depth = pwmdac_fifo_depth();
    words = pwmdac_play_the_tone(&underruns);
    kprintf("pwmdac: core %llu Hz, %u frames a second by its divider; FIFO %u words%s\n",
            (unsigned long long)pwmdac_jh7110_core_hz(), pwmdac_jh7110_rate(0), depth,
            depth >= PWMDAC_FIFO_MAX ? " (**never said full**)" : "");
    kprintf("pwmdac: a 1 kHz tone for 2 s took %llu words: %llu a second, %u looks found it empty\n",
            (unsigned long long)words, (unsigned long long)(words / 2u), underruns);
    prove_the_pwmdac_by_dma(fdt);
}

/* ── the board's jack as /dev/pcm0: the PWM-DAC fed by a DMA ring ─────────── */

static bool jack_takes_rate(void *self, uint32_t rate) {
    uint32_t cnt_n;
    (void)self;
    return pwmdac_jh7110_cnt_n_for(rate, &cnt_n);
}

static int jack_start(void *self, uint32_t rate, const struct pcm_ring *r) {
    const struct dmac_ring ring = {.items = r->items, .items_at = r->items_at,
                                   .buffer_at = r->buffer_at, .periods = r->periods,
                                   .period_bytes = r->period_bytes,
                                   .device = pwmdac_jh7110_fifo(), .request = pwmdac_jh7110_request()};
    uint32_t cnt_n = 0;
    int rc = pwmdac_jh7110_cnt_n_for(rate, &cnt_n) ? pwmdac_jh7110_start(cnt_n) : KERR_INVAL;
    (void)self;
    rc = rc != KERR_OK ? rc : dmac_ring_start(&ring);
    if (rc != KERR_OK) {
        pwmdac_jh7110_stop();
    }
    return rc;
}

static int jack_serve(void *self, uint32_t *periods_done) {
    (void)self;
    return dmac_ring_serve(periods_done);
}

static uint32_t jack_offset(void *self) {
    (void)self;
    return dmac_ring_offset();
}

static void jack_wind_down(void *self) {
    (void)self;
    dmac_ring_wind_down();
}

static bool jack_still_playing(void *self) {
    (void)self;
    return dmac_ring_running();
}

/* The ring first, and the DAC **only when the ring did stop**: a DAC stopped
 * under a running channel drops what it is given and asks for more at once,
 * and the controller would race round the ring on the bus. */
static int jack_stop(void *self) {
    int rc;
    (void)self;
    rc = dmac_ring_stop();
    if (rc == KERR_OK) {
        pwmdac_jh7110_stop();
    }
    return rc;
}

/* The jack, offered as /dev/pcm0 for the sound server (plan E3.1). */
static void offer_the_jack(uint64_t dtb) {
    static struct pcm_port port = {.takes_rate = jack_takes_rate, .start = jack_start,
                                   .serve = jack_serve, .offset = jack_offset,
                                   .wind_down = jack_wind_down, .still_playing = jack_still_playing,
                                   .stop = jack_stop};
    struct fdt fdt;
    int rc = fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES);
    rc = rc != KERR_OK ? rc : pwmdac_jh7110_init(&fdt, PWMDAC_NODE);
    rc = rc != KERR_OK ? rc : dmac_init(&fdt);
    port.interrupt = dmac_interrupt();
    rc = rc != KERR_OK ? rc : pcmdev_install(0, &port);
    kprintf("pcm: /dev/pcm0, the jack, %s (rc %d, interrupt %u)\n", rc == KERR_OK ? "offered" : "NOT offered",
            rc, port.interrupt);
}

/* The watchdog counter's rate, measured against the kernel's own clock over
 * 200 ms: the number every timeout in ticks is converted with. */
static uint64_t watchdog_rate_hz(struct wdt_jh7110 *wdt) {
    uint32_t first, second;
    uint64_t t0, t1;
    if (wdt_jh7110_start_counting(wdt, 0x40000000u) != KERR_OK) {
        return 0;
    }
    first = wdt_jh7110_counter(wdt);
    t0 = timer_ns();
    while (timer_ns() - t0 < 200000000ull) {
    }
    second = wdt_jh7110_counter(wdt);
    t1 = timer_ns();
    (void)wdt_jh7110_stop(wdt);
    return first > second ? (uint64_t)(first - second) * 1000000000ull / (t1 - t0) : 0;
}

/* `minikern.wdtreset=<bit>`: arms control bit `bit` with the run bit and a
 * one-second count, then stops feeding it for ten seconds. A board that
 * comes back through U-Boot names the reset bit; one that says "survived"
 * does not. The board's harness power-cycles it before the next run. */
static void try_the_watchdog_reset(struct wdt_jh7110 *wdt, uint64_t rate) {
    uint32_t bit = (uint32_t)cmdline_number(boot_cmdline, "minikern.wdtreset", 99u);
    uint64_t started = timer_ns();
    if (bit > 31u || rate == 0) {
        return;
    }
    kprintf("wdt: arming control bit %u with a 1 s count, and not feeding it\n", bit);
    (void)wdt_jh7110_set_control(wdt, (uint32_t)rate, 1u | (1u << bit));
    while (timer_ns() - started < 10000000000ull) {
    }
    kprintf("wdt: survived 10 s with control bit %u armed (counter %u)\n", bit,
            wdt_jh7110_counter(wdt));
    (void)wdt_jh7110_stop(wdt);
}

#define I2C_ALIASES 7u /* i2c0..i2c6 on the JH7110 */

static struct i2c_dw i2c_buses[I2C_ALIASES];

static int transfer_on(void *self, uint8_t addr, const uint8_t *out, uint32_t outlen, uint8_t *in,
                       uint32_t inlen) {
    return i2c_dw_transfer(self, addr, out, outlen, in, inlen);
}

/* `/dev/i2c-N` for each bus the tree's `/aliases` names and that comes up:
 * the number is the alias's, as Linux numbers them, so `/dev/i2c-5` is the
 * PMIC's bus here as there. */
static void offer_the_i2c_buses(uint64_t dtb) {
    struct fdt fdt;
    struct fdt_prop p;
    char alias[8] = "i2c0";
    uint32_t offered = 0;
    if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
        return;
    }
    for (uint32_t n = 0; n < I2C_ALIASES; n++) {
        alias[3] = (char)('0' + n);
        if (fdt_get_prop(&fdt, "/aliases", alias, &p) != KERR_OK ||
            i2c_dw_init(&i2c_buses[n], &fdt, (const char *)p.value) != KERR_OK) {
            continue;
        }
        struct i2c_port port = {transfer_on, &i2c_buses[n]};
        offered += i2cdev_install(n, &port) == KERR_OK ? 1u : 0u;
    }
    kprintf("i2c: %u bus(es) offered as /dev/i2c-N\n", offered);
}

/* ── SPI and PWM for programs (ROADMAP §4) ─────────────────────────────── */

static struct spi_pl022 spi0;
static struct pwm_jh7110 pwm_block;
static uint64_t pwm_hz; /* the counter's clock, measured at bring-up */

#define PWM_SYS_CHANNELS 4u  /* 0-3 share the sys node's page; 4-7 are 0x8000 on */
#define JUMPER_OUT 63u       /* the operator's jumper: pad 63 to pad 60 */
#define JUMPER_IN 60u
#define SPI0_TXD 32u         /* GPOUT_SYS_SPI0_TXD */
#define SPI0_RXD 28u         /* GPI_SYS_SPI0_RXD */
#define PWM_CH0_OUT 24u      /* GPOUT_SYS_PWM_CHANNEL0 */
#define PWM_CH0_OE 9u        /* GPOEN_SYS_PWM0_CHANNEL0 */

static int spi_configure(void *self, uint32_t hz) {
    return spi_pl022_configure(self, hz, false);
}

static int spi_exchange(void *self, uint8_t out, uint8_t *in) {
    return spi_pl022_transfer(self, out, in);
}

/* Nanoseconds to whole counter ticks and back: what the counter can do. */
static uint64_t ns_to_ticks(uint64_t ns) {
    return ns * pwm_hz / 1000000000ull;
}

static void pwm_round(void *self, uint64_t *period_ns, uint64_t *duty_ns) {
    (void)self;
    uint64_t period = ns_to_ticks(*period_ns), duty = ns_to_ticks(*duty_ns);
    period = period > 0xffffffffull ? 0xffffffffull : period;
    duty = duty > period ? period : duty;
    *period_ns = period * 1000000000ull / pwm_hz;
    *duty_ns = duty * 1000000000ull / pwm_hz;
}

static int pwm_apply(void *self, uint32_t channel, uint64_t period_ns, uint64_t duty_ns) {
    if (period_ns == 0) {
        return pwm_jh7110_stop(self, channel);
    }
    return pwm_jh7110_start(self, channel, (uint32_t)ns_to_ticks(period_ns),
                            (uint32_t)ns_to_ticks(duty_ns));
}

/* The PWM counter's rate: channel 0 run for 10 ms of the timer. */
static uint64_t measure_pwm_hz(void) {
    uint32_t first, second;
    uint64_t t0;
    (void)pwm_jh7110_start(&pwm_block, 0, 0xffffffffu, 0);
    first = pwm_jh7110_counter(&pwm_block, 0);
    t0 = timer_ns();
    while (timer_ns() - t0 < 10000000ull) {
    }
    second = pwm_jh7110_counter(&pwm_block, 0);
    (void)pwm_jh7110_stop(&pwm_block, 0);
    return (uint64_t)(second - first) * 100u;
}

#define DUTY_SAMPLES 20000u

/* Pad 60's share of high readings, in percent, with PWM channel 0 at
 * `duty` percent of a 100 µs period on pad 63. Sampled at the loop's own
 * pace, which is not locked to the PWM's — so the share converges on the
 * duty cycle rather than aliasing. */
static uint32_t pad_high_percent_at(uint32_t duty) {
    uint32_t high = 0;
    bool level = false;
    (void)pwm_apply(&pwm_block, 0, 100000u, 1000u * duty);
    for (uint32_t i = 0; i < DUTY_SAMPLES; i++) {
        high += gpio_jh7110_read(0, JUMPER_IN, &level) == KERR_OK && level ? 1u : 0u;
        for (volatile uint32_t spin = 0; spin < 37u; spin++) {
        }
    }
    (void)pwm_apply(&pwm_block, 0, 0, 0);
    return high * 100u / DUTY_SAMPLES;
}

static bool near(uint32_t got, uint32_t want) {
    return got + 8u >= want && got <= want + 8u;
}

/* `minikern.pwm.jumper`: channel 0 onto pad 63, read back on pad 60
 * through the operator's jumper, at 25 % and 75 %. The JH7110's PWM is
 * inverted-polarity only (StarFive's driver refuses normal), so a working
 * channel reads 75 and 25. */
static void measure_pwm_through_the_jumper(void) {
    (void)gpio_jh7110_set_input(0, JUMPER_IN);
    (void)gpio_jh7110_set_function(0, JUMPER_OUT, PWM_CH0_OUT, PWM_CH0_OE);
    uint32_t at25 = pad_high_percent_at(25u), at75 = pad_high_percent_at(75u);
    kprintf("pwm: channel 0 at 25%% reads %u%% high, at 75%% reads %u%% high — %s\n", at25, at75,
            near(at25, 75u) && near(at75, 25u)   ? "follows its duty (inverted)"
            : near(at25, 25u) && near(at75, 75u) ? "follows its duty"
                                                 : "does NOT follow its duty");
}

/* `minikern.spi.jumper`: SPI0's transmit line onto pad 63 and its receive
 * line from pad 60, so what a program sends comes back through the
 * operator's jumper; without it the received bytes are the idle line. */
static void route_signals_through_the_jumper(void) {
    if (cmdline_has(boot_cmdline, "minikern.pwm.jumper") && pwm_hz != 0) {
        measure_pwm_through_the_jumper();
    }
    if (cmdline_has(boot_cmdline, "minikern.spi.jumper")) {
        (void)gpio_jh7110_set_input(0, JUMPER_IN);
        (void)gpio_jh7110_route_input(0, SPI0_RXD, JUMPER_IN);
        (void)gpio_jh7110_set_function(0, JUMPER_OUT, SPI0_TXD, 0u /* GPOEN_ENABLE */);
        kprintf("spi: transmit on pad %u, receive from pad %u (the jumper)\n", JUMPER_OUT, JUMPER_IN);
    }
}

/* The header's pads for `/dev/gpio`: all of them are the sys controller's. */
static int header_pad_output(void *self, uint32_t pad, bool high) {
    (void)self;
    return gpio_jh7110_set_output(0, pad, high);
}

static int header_pad_input(void *self, uint32_t pad) {
    (void)self;
    return gpio_jh7110_set_input(0, pad);
}

static int header_pad_read(void *self, uint32_t pad, bool *high) {
    (void)self;
    return gpio_jh7110_read(0, pad, high);
}

static int header_levels(void *self, uint64_t *all) {
    uint32_t low = 0, high = 0;
    int rc = gpio_jh7110_peek(0, gpio_jh7110_input_offset(0), &low);
    (void)self;
    rc = rc != KERR_OK ? rc : gpio_jh7110_peek(0, gpio_jh7110_input_offset(32), &high);
    *all = ((uint64_t)high << 32) | low;
    return rc;
}

/* SPI0 on its header positions, by the v1.3b device tree's spi0 pin group:
 * MOSI on pad 52 (output signal 32), MISO from pad 53 (input signal 28), the
 * clock on pad 48 (output 30, input 26), the select on pad 49 (output 31,
 * input 27); the outputs always enabled. */
static int header_route_spi0(void *self) {
    int rc = gpio_jh7110_set_function(0, 52, SPI0_TXD, 0u);
    (void)self;
    rc = rc != KERR_OK ? rc : gpio_jh7110_set_input(0, 53);
    rc = rc != KERR_OK ? rc : gpio_jh7110_route_input(0, SPI0_RXD, 53);
    rc = rc != KERR_OK ? rc : gpio_jh7110_set_function(0, 48, 30u, 0u);
    rc = rc != KERR_OK ? rc : gpio_jh7110_route_input(0, 26u, 48);
    rc = rc != KERR_OK ? rc : gpio_jh7110_set_function(0, 49, 31u, 0u);
    return rc != KERR_OK ? rc : gpio_jh7110_route_input(0, 27u, 49);
}

static void offer_the_header(void) {
    static const struct gpio_port port = {header_pad_output, header_pad_input, header_pad_read, header_levels, header_route_spi0, NULL};
    kprintf("gpio: /dev/gpio %s\n", gpiodev_install(&port) == KERR_OK ? "offered" : "refused");
}

/* `/dev/spidev0.0` and `/dev/pwmchip0`. */
static void offer_spi_and_pwm(uint64_t dtb) {
    struct fdt fdt;
    if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
        return;
    }
    if (spi_pl022_init(&spi0, &fdt, "/soc/spi@10060000") == KERR_OK) {
        struct spi_port sp = {spi_configure, spi_exchange, &spi0};
        kprintf("spi: /dev/spidev0.0 %s\n", spidev_install(0, 0, &sp) == KERR_OK ? "offered" : "refused");
    }
    if (pwm_jh7110_init(&pwm_block, &fdt, "/soc/pwm@120d0000") == KERR_OK &&
        (pwm_hz = measure_pwm_hz()) != 0) {
        struct pwm_port pp = {PWM_SYS_CHANNELS, pwm_round, pwm_apply, &pwm_block};
        kprintf("pwm: counter at %llu Hz; /dev/pwmchip0 %s\n", (unsigned long long)pwm_hz,
                pwmdev_install(0, &pp) == KERR_OK ? "offered" : "refused");
    }
    route_signals_through_the_jumper();
    offer_the_header();
}

/* The watchdog's counter rate on this board (`minikern.wdtprobe`). */
#define WDT_HZ 24000000u

static struct wdt_jh7110 board_wdt;

static int arm_board_wdt(void *self, uint32_t seconds) {
    (void)self;
    return wdt_jh7110_arm(&board_wdt, seconds * WDT_HZ);
}

static int feed_board_wdt(void *self, uint32_t seconds) {
    (void)self;
    return wdt_jh7110_feed(&board_wdt, seconds * WDT_HZ);
}

static int stop_board_wdt(void *self) {
    (void)self;
    return wdt_jh7110_stop(&board_wdt);
}

/* `minikern.watchdog=<seconds>`: the board resets if nothing feeds it for
 * that long — the kernel from its beat, or a process through
 * /dev/watchdog (kernel/watchdog.h). `minikern.wdtstarve=<seconds>` stops
 * the kernel's feeding after that long: the proof the reset is real. */
static void start_the_watchdog(uint64_t dtb) {
    uint32_t seconds = (uint32_t)cmdline_number(boot_cmdline, "minikern.watchdog", 0);
    uint32_t starve = (uint32_t)cmdline_number(boot_cmdline, "minikern.wdtstarve", 0);
    struct watchdog_port port = {arm_board_wdt, feed_board_wdt, stop_board_wdt, NULL};
    struct fdt fdt;
    int rc;
    if (seconds == 0 || fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
        return;
    }
    rc = wdt_jh7110_init(&board_wdt, &fdt, "/soc/watchdog@13070000");
    rc = rc != KERR_OK ? rc : watchdog_start(&port, seconds, starve);
    kprintf(rc == KERR_OK ? "wdt: armed, %u s, fed by the kernel; /dev/watchdog hands it over\n"
                          : "wdt: not armed for %u s (rc %d)\n",
            seconds, rc);
}

static void prove_the_watchdog(const struct fdt *fdt) {
    struct wdt_jh7110 wdt;
    uint32_t first, second;
    if (wdt_jh7110_init(&wdt, fdt, "/soc/watchdog@13070000") != KERR_OK) {
        kprintf("wdt: /soc/watchdog@13070000 did not bind\n");
        return;
    }
    if (wdt_jh7110_start_counting(&wdt, 0x40000000u) != KERR_OK) {
        return;
    }
    first = wdt_jh7110_counter(&wdt);
    for (volatile uint32_t i = 0; i < 20000u; i++) {
    }
    second = wdt_jh7110_counter(&wdt);
    prove_a_counter_moves("wdt", first, second);
    /* **The window and the search, only when the counter did not move.**
     * They are how this driver's offsets were found — the published ones are
     * wrong for this board — and leaving them on every boot would be noise;
     * leaving them out would mean the next person rediscovers the method.
     * So they run exactly when they are needed. */
    if (second == first) {
        wdt_jh7110_dump(&wdt, 16u);
        if (wdt_jh7110_find_enable(&wdt) == 0) {
            kprintf("wdt: **no candidate register started the counter**\n");
        }
    }
    /* **Stopped again.** It cannot reset the board — the bit is never set —
     * but leaving a counter running that nothing feeds is still a mechanism
     * with no owner, which this file's rules are against. */
    (void)wdt_jh7110_stop(&wdt);
    if (cmdline_has(boot_cmdline, "minikern.wdtprobe")) {
        uint64_t rate = watchdog_rate_hz(&wdt);
        kprintf("wdt: the counter runs at %llu Hz\n", (unsigned long long)rate);
        try_the_watchdog_reset(&wdt, rate);
    }
}

/* A hub on the root port (the VL805's own USB 2.0 hub): what is plugged in
 * behind it, port by port. */
static void report_the_hub_ports(void) {
    uint32_t status[8] = {0};
    int ports = xhci_hub_ports(status, 8u);
    if (ports < 0) {
        kprintf("usb: the hub would not answer (rc %d)\n", ports);
        return;
    }
    kprintf("usb: the hub has %d ports\n", ports);
    for (int p = 0; p < ports && p < 8; p++) {
        kprintf("usb:   hub port %d: %s, %s%s, status %08x\n", p + 1,
                (status[p] & 1u) != 0 ? "connected" : "empty",
                (status[p] & 0x100u) != 0 ? "powered" : "unpowered",
                (status[p] & 0x400u) != 0 ? ", high speed" : ((status[p] & 0x200u) != 0 ? ", low speed" : ""),
                status[p]);
    }
}

/* Boot keyboards and mice on the root ports, as /dev/hid (E4.5): root's
 * alone, 0600, as displayd is root's. `minikern.hidlog` prints each record
 * while nobody holds the device. */
/* A USB disk's number is its blockdev's `self`, and the letter of its name. */
static const char *const usb_disk_name[USBDISK_MAX] = {"sda", "sdb", "sdc", "sdd"};

static uint32_t usb_disk_number(const void *self) {
    return (uint32_t)(uintptr_t)self;
}

static int usb_disk_read(void *self, uint64_t lba, uint32_t count, void *buf) {
    return usbdisk_read(usb_disk_number(self), lba, count, buf);
}

static int usb_disk_write(void *self, uint64_t lba, uint32_t count, const void *buf) {
    return usbdisk_write(usb_disk_number(self), lba, count, buf);
}

static int usb_disk_flush(void *self) {
    return usbdisk_flush(usb_disk_number(self));
}

/* What a disk of each kind is called by its maker, for /proc/disks. */
static const char *disk_model_of(const char *kind, const char *name) {
    if (kind[0] == 'n') {
        return nvme_model();
    }
    return kind[0] == 'u' && name[0] == 's' && name[1] == 'd' ? usbdisk_model((uint32_t)(name[2] - 'a')) : NULL;
}

/* A line written to /proc/diskctl: root's alone, as mount(2) is. */
static int32_t disk_tool_written(const char *text, uint32_t n) {
    return uspace_euid() != 0u ? KERR_PERM : diskctl_written(text, n);
}

/* ── a volume's map and a file's place on it (plan K10.11) ───────────────
 * What a defragmenter draws from. Each file is written with what is asked
 * and then read: `/proc/diskmap` with "<cells> <a path on the volume>",
 * `/proc/fileruns` with a file's path. One asker at a time (root). */
#define MAP_CELLS_MAX 2048u
#define RUNS_MAX 128u

static char map_path[PROCFS_WRITE_MAX], runs_path[PROCFS_WRITE_MAX];
static uint32_t map_cells;

/* The rest of what was written, less its newline, as a path. */
static void take_a_path(char *out, const char *text, uint32_t n) {
    uint32_t len = 0;
    while (len < n && len + 1u < PROCFS_WRITE_MAX && text[len] != '\n' && text[len] != '\0') {
        out[len] = text[len];
        len++;
    }
    out[len] = '\0';
}

static int32_t disk_map_asked(const char *text, uint32_t n) {
    uint32_t cells = 0, at = 0;
    if (uspace_euid() != 0u) {
        return KERR_PERM;
    }
    for (; at < n && text[at] >= '0' && text[at] <= '9'; at++) {
        cells = cells * 10u + (uint32_t)(text[at] - '0');
        cells = cells > MAP_CELLS_MAX ? MAP_CELLS_MAX + 1u : cells;
    }
    if (cells == 0 || cells > MAP_CELLS_MAX || at >= n || text[at] != ' ') {
        return KERR_INVAL;
    }
    map_cells = cells;
    take_a_path(map_path, text + at + 1u, n - at - 1u);
    return (int32_t)n;
}

/* "blocks <the volume's> cells <n>", then a line of n digits: how full each
 * part is, 0 to 9. "error <rc>" when the volume cannot be mapped. */
static uint32_t disk_map_text(char *out, uint32_t room) {
    static uint8_t level[MAP_CELLS_MAX];
    uint64_t blocks = 0;
    int rc = map_cells != 0 ? xfsmount_space_map(map_path, level, map_cells, &blocks) : KERR_INVAL;
    uint32_t at;
    if (rc != KERR_OK || room < map_cells + 64u) {
        return (uint32_t)kfmt_snprintf(out, room, "error %d\n", rc != KERR_OK ? rc : KERR_NOMEM);
    }
    at = (uint32_t)kfmt_snprintf(out, room, "blocks %llu cells %u\n", (unsigned long long)blocks, map_cells);
    for (uint32_t i = 0; i < map_cells; i++) {
        out[at++] = (char)('0' + level[i]);
    }
    out[at++] = '\n';
    return at;
}

static int32_t file_runs_asked(const char *text, uint32_t n) {
    if (uspace_euid() != 0u) {
        return KERR_PERM;
    }
    take_a_path(runs_path, text, n);
    return (int32_t)n;
}

/* "runs <how many the file has> blocks <the volume's>", then a line "<first
 * block> <blocks>" for each of the first RUNS_MAX. "error <rc>" for no such
 * file, a folder, or a file on another filesystem. */
static uint32_t file_runs_text(char *out, uint32_t room) {
    static struct xfsmount_run run[RUNS_MAX];
    uint32_t count = 0, at;
    uint64_t blocks = 0;
    int rc = runs_path[0] != '\0' ? xfsmount_file_runs(runs_path, run, RUNS_MAX, &count, &blocks) : KERR_INVAL;
    if (rc != KERR_OK) {
        return (uint32_t)kfmt_snprintf(out, room, "error %d\n", rc);
    }
    at = (uint32_t)kfmt_snprintf(out, room, "runs %u blocks %llu\n", count, (unsigned long long)blocks);
    for (uint32_t i = 0; i < count && i < RUNS_MAX && at + 48u < room; i++) {
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "%llu %u\n", (unsigned long long)run[i].first, run[i].blocks);
    }
    return at;
}

/* The disks listed and a tool's commands taken (plan K10.7). */
static void start_the_disk_tool_files(void) {
    diskctl_set_model_of(disk_model_of);
    diskctl_set_sync(xfsmount_flush);
    diskctl_set_xfs(xfsmount_check, xfsmount_repair);
    (void)procfs_add("/proc/volumecaches", volumes_caches_text);
    (void)procfs_add("/proc/disks", diskctl_disks_text);
    (void)procfs_add("/proc/diskctl", diskctl_state_text);
    (void)procfs_add_writer("/proc/diskctl", disk_tool_written);
    (void)procfs_add("/proc/diskmap", disk_map_text);
    (void)procfs_add_writer("/proc/diskmap", disk_map_asked);
    (void)procfs_add("/proc/fileruns", file_runs_text);
    (void)procfs_add_writer("/proc/fileruns", file_runs_asked);
}

/* USB disk `n`, which is up, listed as `sda` (and on) with its volumes. */
static void list_a_usb_disk(uint32_t n) {
    const char *name = usb_disk_name[n];
    int rc = disk_add(&(struct blockdev){.self = (void *)(uintptr_t)n, .read = usb_disk_read, .write = usb_disk_write,
                                         .flush = usb_disk_flush, .block_size = usbdisk_block_bytes(n),
                                         .blocks = usbdisk_blocks(n)},
                      name);
    kprintf("usbdisk: %d volume(s) listed as %s (rc below 0: not listed); mounted when somebody opens one\n", rc, name);
}

/* The USB disks plugged in at boot: brought up and listed (plan K10.1). */
static void start_the_usb_disks(void) {
    int up = usbdisk_install();
    (void)procfs_add("/proc/usbdisk", usbdisk_text);
    for (uint32_t n = 0; up > 0 && n < USBDISK_MAX; n++) {
        if (usbdisk_present(n)) {
            list_a_usb_disk(n);
        }
    }
}

/* A line written to /proc/usbconfig: root's alone, as it makes the kernel talk to a device. */
static int32_t usb_config_asked(const char *text, uint32_t n) {
    return uspace_euid() != 0u ? KERR_PERM : usbconfig_ask(text, n);
}

/* The scheduler's answer to a tick taken without the kernel lock, as the trap handler's port wants it. */
static int free_tick_for_the_trap(void) {
    return (int)sched_tick_free();
}

static int free_poke_for_the_trap(bool really) {
    return (int)sched_poke_free(really);
}

/* The USB sound devices and the camera plugged in at boot (plans K10.2, K10.3). */
static void offer_to_the_other_drivers(uint32_t device);

static void start_the_usb_sound(void) {
    uint32_t count = xhci_enumerate_all();
    (void)procfs_add("/proc/usbaudio", usbaudio_text);
    (void)procfs_add("/proc/usbvideo", usbvideo_text);
    (void)procfs_add("/proc/usbconfig", usbconfig_text);
    (void)procfs_add_writer("/proc/usbconfig", usb_config_asked);
    (void)procfs_add("/proc/usbbt", usbbt_text);
    (void)procfs_add("/proc/usbraw", usbraw_text);
    (void)procfs_add("/proc/usbbulk", usbbulk_text);
    (void)procfs_add("/proc/usbwifi", usbwifi_text);
    for (uint32_t device = 0; device < count; device++) {
        offer_to_the_other_drivers(device);
    }
}

/* ── USB devices that come and go (plan K10.1) ─────────────────────────── */

static bool volume_is_mounted(uint32_t vol) {
    bool ro = false;
    return volumes_mount_point_of(vol, &ro) != NULL;
}

/* A bit for each USB disk that was pulled out and is still listed, because
 * a file on it is open; and one for each device that came when no number
 * was free, waiting for one. */
static uint32_t usb_disks_leaving;
static uint32_t usb_devices_waiting;

/* Whether volume `v` is on the listed disk `d`. */
static bool volume_is_on(uint32_t v, uint32_t d) {
    struct disk_place place;
    return disk_volume_place(v, &place) && place.disk == d;
}

/* Pulled-out USB disk `n`: its volumes unmounted and the disk taken off the
 * list. While a program has a file open on one it stays (every read
 * failing) and keeps its number, and this is tried again at the next look. */
static void put_a_usb_disk_away(uint32_t n) {
    uint32_t d = disk_named(usb_disk_name[n]);
    bool leaving;
    for (uint32_t v = 0; d != DISK_NONE && v < disk_volume_count(); v++) {
        if (volume_is_on(v, d)) {
            (void)volumes_umount_lost(v);
        }
    }
    leaving = d != DISK_NONE && disk_remove(d, volume_is_mounted) == KERR_BUSY;
    usb_disks_leaving = (usb_disks_leaving & ~(1u << n)) | (leaving ? 1u << n : 0u);
    usbdisk_keep_number(n, leaving);
}

/* Whether a volume of USB disk `n` is mounted. */
static bool a_volume_of_usb_disk_is_mounted(uint32_t n) {
    uint32_t d = disk_named(usb_disk_name[n]);
    for (uint32_t v = 0; d != DISK_NONE && v < disk_volume_count(); v++) {
        if (volume_is_on(v, d) && volume_is_mounted(v)) {
            return true;
        }
    }
    return false;
}

static void bring_a_usb_disk(uint32_t device) {
    int n = usbdisk_attach(device);
    if (n >= 0) {
        list_a_usb_disk((uint32_t)n);
    } else if (n == KERR_BUSY) {
        usb_devices_waiting |= 1u << device;
        kprintf("usbdisk: a disk came and every number is taken or still in use; it waits\n");
    }
}

/* Each second: disks still leaving tried again, then the devices that waited. */
static void settle_the_usb_disks(void) {
    uint32_t waiting = usb_devices_waiting;
    for (uint32_t n = 0; n < USBDISK_MAX; n++) {
        if ((usb_disks_leaving & (1u << n)) != 0) {
            put_a_usb_disk_away(n);
        }
    }
    usb_devices_waiting = 0;
    for (uint32_t device = 0; waiting != 0 && device < XHCI_DEVICES; device++) {
        if ((waiting & (1u << device)) != 0) {
            bring_a_usb_disk(device);
        }
    }
}

/* A device offered to the drivers of what is no keyboard and no disk. */
static void offer_to_the_other_drivers(uint32_t device) {
    (void)usbaudio_attach(device);
    (void)usbvideo_attach(device);
    (void)usbbt_attach(device);
    if (usbwifi_attach(device) == KERR_NOENT) {
        usbraw_came(device); /* a Wi-Fi adapter is its maker's own too, and is not a program's to hold raw */
        usbbulk_came(device);
    }
}

/* The same drivers told a device is gone. */
static void take_from_the_other_drivers(uint32_t device) {
    (void)usbaudio_gone(device);
    (void)usbvideo_gone(device);
    (void)usbbt_gone(device);
    (void)usbraw_gone(device);
    (void)usbbulk_gone(device);
    (void)usbwifi_gone(device);
}

static void usb_device_came(uint32_t device) {
    hiddev_usb_came(device);
    bring_a_usb_disk(device);
    offer_to_the_other_drivers(device);
}

static void usb_device_went(uint32_t device) {
    int n = usbdisk_gone(device);
    hiddev_usb_went(device);
    take_from_the_other_drivers(device);
    usb_devices_waiting &= ~(1u << device);
    if (n >= 0) {
        diskctl_disk_went(usb_disk_name[n], a_volume_of_usb_disk_is_mounted((uint32_t)n), usbdisk_model((uint32_t)n));
        put_a_usb_disk_away((uint32_t)n);
    }
}

#define USB_LOOK_NS 1000000000ull
/* The second look at something just plugged in: a plug has stopped bouncing
 * by then (USB's debounce interval is 100 ms), and a keyboard plugged in is
 * not kept waiting a whole second more (Matt, 2026-12-29: "USB needed like 5
 * seconds to catch up"). */
#define USB_SECOND_LOOK_NS 150000000ull
#define USB_WATCH_PRIORITY 0u /* an ordinary thread: a plug waits a second anyway */

/* The usbwatch thread: a look at the ports every second. Ends never.
 *
 * It is also the sign that threads run, so from here a wait for a transfer
 * lets the kernel lock go (`xhci_waits_unlocked`): a format writes for many
 * seconds, and the desktop is not to stand still for them.
 * `minikern.usbheld` keeps the waits under the lock, as a control. */
static void watch_the_usb(void *arg) {
    static const struct xhci_watch watch = {.came = usb_device_came, .went = usb_device_went};
    (void)arg;
    if (!cmdline_has(boot_cmdline, "minikern.usbheld")) {
        xhci_waits_unlocked();
    }
    for (;;) {
        (void)sched_sleep_until(timer_ns() + (xhci_rescan_left_something() ? USB_SECOND_LOOK_NS : USB_LOOK_NS));
        settle_the_usb_disks();
        (void)xhci_rescan(&watch);
        (void)volumes_flush_fat_owed(); /* a stick's FAT is at most this second behind */
    }
}

/* A report from a pipe that is no keyboard's or mouse's: the Bluetooth
 * dongle's, or a device's that a program holds. Each knows its own pipes. */
static void reports_that_are_no_keyboards(void *ctx, uint32_t pipe, const uint8_t *data, uint32_t length) {
    usbbt_report(ctx, pipe, data, length);
    usbraw_report(ctx, pipe, data, length);
    usbwifi_report(ctx, pipe, data, length);
}

static void start_the_keyboards_and_mice(void) {
    const struct device_owner root_only = {0600u, 0u, 0u};
    int rc = hiddev_install(&root_only, cmdline_has(boot_cmdline, "minikern.hidlog"));
    (void)procfs_add("/proc/usb", hiddev_usb_text); /* whatever was found, a keyboard or not */
    start_the_usb_disks();
    (void)usbbt_install(&root_only); /* before the devices are looked at: a dongle there at boot is taken then */
    (void)usbraw_install(&root_only);
    (void)usbbulk_install(&root_only);
    (void)usbwifi_install_with(&root_only, &(struct usbwifi_network){.up = knet_carry_over, .down = knet_carry_back, .serve = knet_serve_over});
    hiddev_other_reports(reports_that_are_no_keyboards);
    start_the_usb_sound();
    start_the_disk_tool_files();
    if (sched_start_kernel_thread("usbwatch", watch_the_usb, NULL, USB_WATCH_PRIORITY) != KERR_OK) {
        kprintf("usb: no thread to watch the ports: what is plugged in later is not seen\n");
    }
    if (rc == KERR_NOENT) {
        kprintf("usbhid: no boot keyboard or mouse\n");
        return;
    }
    kprintf("usbhid: %s rc %d\n", HIDDEV_PATH, rc);
}

/* USB: the VL805 the PCIe work has been enumerating and ignoring.
 *
 * Reported in stages because each is provable on its own — the controller's
 * own description of itself first, then whether it reached its running
 * state, then what is attached. A version and a port count that are
 * plausible say the register window is right; a controller that runs says
 * the rings and the DMA are right; a port that enables says it can see the
 * operator's flash drive. */
static void bring_up_usb(void) {
    uint32_t version = 0, ports = 0, slots = 0;
    int rc;
    xhci_trace_ports(cmdline_has(boot_cmdline, "minikern.usbtrace"));
    rc = xhci_init();
    if (rc == KERR_NOENT) {
        kprintf("usb: no XHCI controller on the bus\n");
        return;
    }
    xhci_describe(&version, &ports, &slots);
    kprintf("usb: xhci %x.%x, %u ports, %u device slots\n", (version >> 8) & 0xffu,
            version & 0xffu, ports, slots);
    if (rc != KERR_OK || !xhci_running()) {
        kprintf("usb: **the controller did not reach its running state** (rc %d)\n", rc);
        return;
    }
    kprintf("usb: the controller is running\n");
    {
        uint32_t attached = xhci_scan_ports();
        kprintf("usb: %u port(s) with something attached, contexts %u bytes\n", attached,
                xhci_context_bytes());
    }
    {
        struct xhci_device dev = {0};
        int rc = xhci_enumerate_first_port(&dev);
        if (rc == KERR_OK) {
            /* **The vendor and product the device reports**, which is the
             * assertion: those bytes came out of the device over a control
             * transfer, so the slot, both contexts, the Address Device
             * command, the transfer ring and the event ring all worked. A
             * plausible-looking driver that had any of them wrong would time
             * out or return zeroes here. */
            kprintf("usb: port %u slot %u speed %u: %04x:%04x, class %02x, ep0 packet %u\n",
                    dev.port, dev.slot, dev.speed, dev.vendor, dev.product, dev.device_class,
                    dev.max_packet0);
            kprintf("usb: a device descriptor was read over a control transfer\n");
            if (dev.device_class == 0x09u) {
                report_the_hub_ports();
            }
        } else {
            kprintf("usb: no device could be enumerated (rc %d)\n", rc);
        }
    }
    start_the_keyboards_and_mice();
}

/* ── the SoC's temperature, through /proc ──────────────────────────────── */

/* The sensor, kept for as long as the kernel runs: `/proc/thermal` is read
 * whenever somebody asks, so the block stays clocked and converting rather
 * than being brought up per read. */
static struct temp_jh7110 soc_temp;

/* Writes a signed millidegree value as degrees with three decimals.
 *
 * By hand because the formatter has no `%f` and should not grow one for this
 * — and because a temperature rendered by integer division has to handle a
 * negative value without the sign being lost from the fraction, which is the
 * one thing that goes wrong here. `-500` is `-0.500`, not `0.-500`. */
static uint32_t write_degrees(char *out, uint32_t room, int32_t mdeg) {
    uint32_t at = 0;
    int32_t whole = mdeg / 1000;
    int32_t frac = mdeg % 1000;
    if (frac < 0) {
        frac = -frac;
    }
    if (mdeg < 0 && whole == 0) {
        /* The sign lives on the whole part, and a whole part of zero has
         * nowhere to put it. */
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "-");
    }
    at += (uint32_t)kfmt_snprintf(out + at, room - at, "%d.%03d", whole, frac);
    return at;
}

/* `/proc/thermal`: the die temperature, in the two forms anybody wants.
 *
 * The millidegree line is first and is named the way Linux's thermal
 * interface names it, so a script that already reads
 * `/sys/class/thermal/thermal_zone0/temp` needs one path changed and no
 * parsing changed. The human line is for a person reading it over the
 * network, which on this board is the usual case.
 *
 * The **raw** conversion is reported too. It is what separates a wrong
 * answer from a wrong sensor: the arithmetic is one multiply and a subtract,
 * so if the degrees look implausible the raw value says immediately whether
 * the block is returning nonsense or the formula is. */
/* **What the cooling actually did, once the board has been busy.**
 *
 * One reading at bring-up says the sensor works and nothing about whether
 * the heatsink is coping: the die is coldest at the moment the kernel first
 * looks at it. The range over the whole boot is the number that answers the
 * question, and it is free because the housekeeping beat has been sampling
 * all along.
 *
 * The reading count is printed with it because a range drawn from a handful
 * of samples is not a range — if the beat was not running, this says so by
 * reporting a small number rather than by looking plausible. */
static void report_the_thermal_range(void) {
    int32_t lowest;
    int32_t highest;
    uint64_t readings;
    temp_jh7110_extremes(&soc_temp, &lowest, &highest, &readings);
    if (readings == 0) {
        return; /* no sensor, or it never gave a plausible reading */
    }
    {
        char low[16];
        char high[16];
        low[write_degrees(low, sizeof low - 1, lowest)] = '\0';
        high[write_degrees(high, sizeof high - 1, highest)] = '\0';
        kprintf("temp: %s to %s over %llu readings\n", low, high,
                (unsigned long long)readings);
    }
}

/* `/proc/net/dwmac`: the Ethernet driver's counts since boot. `by_poll` is
 * the frames that waited for the housekeeping beat instead of arriving by
 * interrupt: a running measure of the late-receive latency
 * (docs/STABILITY.md K2) that the boot report could only give once. */
static uint32_t dwmac_file(char *out, uint32_t room) {
    struct dwmac_counters c;
    dwmac_read_counters(&c);
    if (!c.present) {
        return (uint32_t)kfmt_snprintf(out, room, "present: no\n");
    }
    return (uint32_t)kfmt_snprintf(
        out, room,
        "mbit: %u\nreceived: %llu\nby_interrupt: %llu\nby_poll: %llu\ninterrupts: %llu\n"
        "rx_resumed: %llu\ndropped: %llu\nsent: %llu\ntx_full: %llu\noverlapping_polls: %llu\ntx_behind: %llu\n"
        "mac_debug: %08x\ntxq0_debug: %08x\ntx_flow: %08x\nrx_flow: %08x\n",
        c.mbit, (unsigned long long)c.received, (unsigned long long)c.by_interrupt,
        (unsigned long long)(c.received - c.by_interrupt), (unsigned long long)c.interrupts,
        (unsigned long long)c.resumed, (unsigned long long)c.dropped,
        (unsigned long long)c.sent, (unsigned long long)c.tx_full,
        (unsigned long long)c.overlaps, (unsigned long long)c.tx_behind, c.mac_debug,
        c.txq_debug, c.tx_flow, c.rx_flow);
}

/* Cycles at the current CPU clock, as microseconds: approximate when the
 * governor has changed the clock since, which is why the cycles are printed
 * beside it. */
static uint64_t cycles_as_us(uint64_t cycles) {
    uint32_t khz = cpufreq_jh7110_current_khz();
    return khz != 0u ? cycles * 1000u / khz : 0u;
}

/* `/proc/klock`: the kernel lock since boot. Every trap takes it, so a long
 * hold delays every interrupt behind it, the network's included: the worst
 * hold, its caller (resolve with `nm` against `minikern_board_elf`) and its
 * tag (`klock.h`) are the first suspects for a late reply
 * (docs/STABILITY.md K2). */
/* The worst hold's trail as one line of tags, oldest first. */
static uint32_t put_worst_trail(char *out, uint32_t room) {
    uint64_t tags[8];
    uint32_t n = klock_worst_trail(tags, 8u);
    uint32_t at = (uint32_t)kfmt_snprintf(out, room, "worst_hold_trail:");
    for (uint32_t i = 0; i < n && at < room; i++) {
        at += (uint32_t)kfmt_snprintf(out + at, room - at, " %llx", (unsigned long long)tags[i]);
    }
    return at < room ? at + (uint32_t)kfmt_snprintf(out + at, room - at, "\n") : at;
}

/* `/proc/sleeps`: how late `sched_sleep_until`'s sleepers woke, in two parts. */
static uint32_t sleeps_file(char *out, uint32_t room) {
    uint64_t l[5];
    sched_sleep_lateness(l);
    uint64_t n = l[0] != 0u ? l[0] : 1u;
    return (uint32_t)kfmt_snprintf(out, room,
                                   "woken_by_the_tick: %llu\ntick_late_us: avg %llu max %llu\n"
                                   "then_to_run_us: avg %llu max %llu\n",
                                   (unsigned long long)l[0], (unsigned long long)(l[1] / n / 1000u),
                                   (unsigned long long)(l[2] / 1000u), (unsigned long long)(l[3] / n / 1000u),
                                   (unsigned long long)(l[4] / 1000u));
}

static uint32_t klock_file(char *out, uint32_t room) {
    uint64_t acquires, waited, wait_cycles, worst_wait, held, worst_held;
    uint32_t at;
    klock_contention(&acquires, &waited, &wait_cycles, &worst_wait);
    klock_held_times(&held, &worst_held);
    at = (uint32_t)kfmt_snprintf(
        out, room,
        "acquisitions: %llu\ncontended: %llu\nwait_us_total: %llu\nworst_wait_us: %llu\n"
        "held_us_total: %llu\nworst_hold_us: %llu\nworst_hold_cycles: %llu\n"
        "worst_hold_caller: %016llx\nworst_hold_tag: %016llx\nworst_hold_syscall: %lld\ncpu_khz: %u\nexit_races_left: %u\nunlocked_polls: %llu\n",
        (unsigned long long)acquires, (unsigned long long)waited,
        (unsigned long long)cycles_as_us(wait_cycles), (unsigned long long)cycles_as_us(worst_wait),
        (unsigned long long)cycles_as_us(held), (unsigned long long)cycles_as_us(worst_held),
        (unsigned long long)worst_held, (unsigned long long)klock_worst_caller(),
        (unsigned long long)klock_worst_tag(), (long long)klock_worst_syscall(),
        cpufreq_jh7110_current_khz(), sched_told_to_leave(), (unsigned long long)irqwait_polled_count());
    {
        uint64_t scans, scan_cycles;
        sched_deadline_scan_cost(&scans, &scan_cycles);
        at += at < room ? (uint32_t)kfmt_snprintf(out + at, room - at,
                                                   "deadlines_by: %s\ndeadline_scans: %llu\ndeadline_scan_us: %llu\n"
                                                   "unbalanced_holds: %u\nrefused_dying_spawns: %u\n"
                                                   "orphans_given_to_init: %u\nsibling_lock_handovers: %u\ndead_space_refusals: %u\nlate_siblings: %u\nkernel_table_resumes: %u\n",
                                                   sched_deadlines() == SCHED_DEADLINES_BY_HEAP ? "heap" : "scan",
                                                   (unsigned long long)scans,
                                                   (unsigned long long)cycles_as_us(scan_cycles),
                                                   sched_unbalanced_holds(), sched_refused_dying_spawns(),
                                                   uspace_orphans_given(), sched_lock_handovers(),
                                                   sched_dead_space_refusals(), uspace_late_siblings(),
                                                   sched_kernel_table_resumes())
                        : 0u;
    }
    {
        uint64_t woken, unfiltered, changes;
        pollwait_counts(&woken, &unfiltered, &changes);
        at += at < room ? (uint32_t)kfmt_snprintf(out + at, room - at,
                                                   "readiness_changes: %llu\npollers_woken: %llu\npollers_woken_unfiltered: %llu\n",
                                                   (unsigned long long)changes, (unsigned long long)woken,
                                                   (unsigned long long)unfiltered)
                        : 0u;
        at += at < room ? (uint32_t)kfmt_snprintf(out + at, room - at, "count_drifts: %llu\n",
                                                   (unsigned long long)sched_count_drifts())
                        : 0u;
        {
            struct sched_queue_counts q;
            sched_queue_counts(&q);
            at += at < room ? (uint32_t)kfmt_snprintf(out + at, room - at,
                                                       "run_queues: %u\nresumes: %llu\nmigrations: %llu\nsteals: %llu\n"
                                                       "pushes: %llu\nwake_preempts: %llu\n",
                                                       q.queues, (unsigned long long)q.resumes,
                                                       (unsigned long long)q.migrations, (unsigned long long)q.steals,
                                                       (unsigned long long)q.pushes, (unsigned long long)q.wake_preempts)
                            : 0u;
        }
        {
            uint64_t plain, full;
            sched_return_counts(&plain, &full);
            at += at < room ? (uint32_t)kfmt_snprintf(out + at, room - at, "plain_returns: %llu\nfull_returns: %llu\n",
                                                       (unsigned long long)plain, (unsigned long long)full)
                            : 0u;
        }
    }
    {
        uint64_t reads, sets, left;
        timer_firmware_calls(&reads, &sets, &left);
        at += at < room ? (uint32_t)kfmt_snprintf(out + at, room - at,
                                                   "counter_reads: %llu\ncomparator_sets: %llu\narms_left_alone: %llu\n",
                                                   (unsigned long long)reads, (unsigned long long)sets,
                                                   (unsigned long long)left)
                        : 0u;
    }
    {
        uint64_t answered, refused;
        trap_fast_call_counts(&answered, &refused);
        at += at < room ? (uint32_t)kfmt_snprintf(out + at, room - at, "calls_without_the_lock: %llu\nguarded_store_faults: %llu\n",
                                                   (unsigned long long)answered, (unsigned long long)refused)
                        : 0u;
    }
    return at < room ? at + put_worst_trail(out + at, room - at) : at;
}

/* The die's temperature for `/dev/system_info`. */
static bool read_the_thermometer(int32_t *millidegrees) {
    *millidegrees = temp_jh7110_millidegrees(&soc_temp);
    return *millidegrees != TEMP_UNREADABLE;
}

static uint32_t thermal_file(char *out, uint32_t room) {
    int32_t mdeg = temp_jh7110_millidegrees(&soc_temp);
    uint32_t at = 0;
    if (mdeg == TEMP_UNREADABLE) {
        return (uint32_t)kfmt_snprintf(out, room,
                                   "temp_millidegrees: unreadable\nraw: %u\nsensor: %s\n",
                                   temp_jh7110_raw(&soc_temp),
                                   soc_temp.up ? "out of range" : "not bound");
    }
    at += (uint32_t)kfmt_snprintf(out + at, room - at, "temp_millidegrees: %d\n", mdeg);
    at += (uint32_t)kfmt_snprintf(out + at, room - at, "temp_celsius: ");
    at += write_degrees(out + at, room - at, mdeg);
    at += (uint32_t)kfmt_snprintf(out + at, room - at, "\n");
    at += (uint32_t)kfmt_snprintf(out + at, room - at, "raw: %u\n", temp_jh7110_raw(&soc_temp));
    at += (uint32_t)kfmt_snprintf(out + at, room - at, "sensor: starfive,jh7110-temp\n");
    {
        int32_t lowest;
        int32_t highest;
        uint64_t readings;
        temp_jh7110_extremes(&soc_temp, &lowest, &highest, &readings);
        if (readings != 0) {
            at += (uint32_t)kfmt_snprintf(out + at, room - at, "lowest_millidegrees: %d\n",
                                          lowest);
            at += (uint32_t)kfmt_snprintf(out + at, room - at, "highest_millidegrees: %d\n",
                                          highest);
            at += (uint32_t)kfmt_snprintf(out + at, room - at, "highest_celsius: ");
            at += write_degrees(out + at, room - at, highest);
            at += (uint32_t)kfmt_snprintf(out + at, room - at, "\n");
            at += (uint32_t)kfmt_snprintf(out + at, room - at, "readings: %llu\n",
                                          (unsigned long long)readings);
        }
    }
    return at;
}

/* The framebuffer's mode: `minikern.vfb=<width>x<height>`, or the HDMI
 * mode when only `minikern.hdmi=` is given. KERR_NOENT when neither asks
 * for one; a malformed value is said and refused — it would otherwise size
 * an allocation. */
/* The mode `minikern.hdmi=auto` settled on, decided once: the framebuffer
 * is sized from it and HDMI started with it, and the monitor is read once. */
static struct fb_mode chosen_hdmi_mode;
static bool hdmi_mode_chosen;

/* What the monitor says it prefers, for /proc/display: "1920x1080", or
 * "unknown" while none was read. */
static char monitor_prefers[16] = "unknown";

/* `minikern.hdmi=auto`, which is also what no `minikern.hdmi` means (Matt,
 * 2026-12-24): the best mode for the monitor (display_mode_best: its own,
 * or the largest the transmitter has that fits it), and the largest with no
 * monitor to ask — said either way, with the reason. */
static int choose_the_hdmi_mode(const struct fdt *fdt, struct fb_mode *out) {
    char text[16];
    struct edid_info e;
    int rc = display_jh7110_read_monitor(fdt, &e);
    const struct display_timing *t = display_mode_best(rc == KERR_OK ? &e : NULL);
    size_t n = kfmt_snprintf(text, sizeof text, "%ux%u", t->hactive, t->vactive);
    if (rc == KERR_OK) {
        (void)kfmt_snprintf(monitor_prefers, sizeof monitor_prefers, "%ux%u", e.preferred.hactive, e.preferred.vactive);
        kprintf("display: auto: %s \"%s\" prefers %s; driven at %s\n", e.vendor, e.name, monitor_prefers, text);
    } else {
        kprintf("display: auto: %s; %s, the largest there is\n",
                rc == KERR_NODEV ? "no monitor (hot-plug low)" : "no readable EDID", text);
    }
    return fbinfo_parse_mode(text, n, out);
}

/* `minikern.hdmi`'s mode: parsed, or for `auto` chosen from the monitor. */
static int hdmi_mode(const struct fdt *fdt, const char *spec, size_t len, struct fb_mode *out) {
    if (len == 4u && spec[0] == 'a' && spec[1] == 'u' && spec[2] == 't' && spec[3] == 'o') {
        if (!hdmi_mode_chosen && fdt != NULL &&
            choose_the_hdmi_mode(fdt, &chosen_hdmi_mode) == KERR_OK) {
            hdmi_mode_chosen = true;
        }
        *out = chosen_hdmi_mode;
        return hdmi_mode_chosen ? KERR_OK : KERR_NODEV;
    }
    return fbinfo_parse_mode(spec, len, out);
}

/* The display is on by default (Matt, 2026-12-20, display-plan.md §9).
 * `minikern.hdmi=off` turns it off; `minikern.vfb=` alone is a framebuffer
 * with no display, as it always was. */
static const char hdmi_default[] = "auto";

/* `minikern.hdmi`'s value, the default when it is absent and no
 * `minikern.vfb` is given, or NULL for `off`. */
static const char *hdmi_spec(size_t *len) {
    const char *spec = cmdline_value(boot_cmdline, "minikern.hdmi", len);
    if (spec == NULL && cmdline_value(boot_cmdline, "minikern.vfb", len) == NULL) {
        *len = sizeof hdmi_default - 1u;
        return hdmi_default;
    }
    if (spec != NULL && *len == 3u && spec[0] == 'o' && spec[1] == 'f' && spec[2] == 'f') {
        return NULL;
    }
    return spec;
}

static int framebuffer_mode(const struct fdt *fdt, struct fb_mode *mode) {
    size_t len = 0;
    const char *spec = cmdline_value(boot_cmdline, "minikern.vfb", &len);
    const char *option = "minikern.vfb";
    bool hdmi = false;
    int rc;
    if (spec == NULL) {
        spec = hdmi_spec(&len);
        option = "minikern.hdmi";
        hdmi = true;
    }
    if (spec == NULL) {
        return KERR_NOENT;
    }
    rc = hdmi ? hdmi_mode(fdt, spec, len, mode) : fbinfo_parse_mode(spec, len, mode);
    if (rc != KERR_OK) {
        kprintf("fb: %s=%.*s refused (rc %d)\n", option, (int)len, spec, rc);
    }
    return rc;
}

/* The overlay a program put up (`MINIKERN_FBIO_OVERLAY`): its picture is
 * flushed from the L2 on the display beat, as the frame is, so what the
 * program keeps drawing there reaches the controller. */
static struct {
    phys_t image;
    uint64_t bytes;
} program_overlay;

/* Writes the framebuffer back from the L2 ten times a second while HDMI
 * shows it, so what programs draw reaches the display controller. */
#define DISPLAY_REFRESH_NS 100000000ull

/* Every DISPLAY_REFRESH_NS, on a beat of its own: the hot-plug watcher,
 * then the flush. */
/* The boot screen (E2.14): drawn into the frame when the display starts,
 * its bar filled on every refresh beat with how far the boot is
 * (core/bootprogress.h) until a program takes the display. */
static struct {
    bool on;
    uint64_t programs; /* uspace_programs_started when the bar last looked */
    struct bootprogress progress;
    struct bootlogo_frame f;
} boot_screen;

static void show_the_boot_screen(phys_t base, const struct fb_mode *fb) {
    boot_screen.f = (struct bootlogo_frame){mmu_phys_to_virt(base), fb->width, fb->height,
                                            fb->stride / 4u};
    boot_screen.on = bootlogo_draw(&boot_screen.f, 0u);
    boot_screen.programs = uspace_programs_started();
    bootprogress_reach(&boot_screen.progress, BOOTPROGRESS_SCREEN_ON);
}

/* The boot got as far as `permille` (core/bootprogress.h's marks). */
static void boot_screen_reached(uint32_t permille) {
    bootprogress_reach(&boot_screen.progress, permille);
}

#define BOOT_SCREEN_PROGRAMS_A_BEAT 64u /* a bound on one beat's catching up */

static void move_the_boot_screen(void) {
    uint64_t started = uspace_programs_started();
    if (!boot_screen.on) {
        return;
    }
    if (fbdev_taken()) {
        /* A program's from here. The boot screen's last act is a full bar:
         * the desktop fades in from this picture, and services that still
         * load must not leave it looking unfinished (Matt, 2026-12-23). */
        (void)bootlogo_draw_progress(&boot_screen.f, BOOTLOGO_DONE);
        boot_screen.on = false;
        return;
    }
    for (uint32_t i = 0; i < BOOT_SCREEN_PROGRAMS_A_BEAT && boot_screen.programs < started; i++) {
        bootprogress_program_started(&boot_screen.progress);
        boot_screen.programs++;
    }
    (void)bootlogo_draw_progress(&boot_screen.f, bootprogress_step(&boot_screen.progress));
}

static void refresh_display_from_beat(void) {
    uint64_t offset = 0, bytes = 0;
    display_jh7110_watch_hotplug();
    move_the_boot_screen();
    display_vsync_report();
    /* Only what programs marked, once one marks anything (fbdev). */
    if (!fbdev_take_dirty(&offset, &bytes)) {
        display_jh7110_refresh();
    } else if (bytes != 0) {
        display_jh7110_refresh_range(offset, bytes);
    }
    if (program_overlay.bytes != 0u) {
        (void)ccache_flush_range(program_overlay.image, program_overlay.bytes);
    }
}

/* The cursor's image, in the kernel's own image so that it is below 4 GiB
 * (the controller takes 32-bit addresses) and needs no allocator. */
static uint32_t cursor_image[CURSOR_PIXELS] __attribute__((aligned(4096)));

/* `minikern.hdmicursor`: the arrow in the hardware cursor at (`x`, `y`),
 * and the registers read back — the proof the controller took it. Whether
 * it shows is a monitor's question (ROADMAP §10, by eye). */
static void show_the_cursor(uint32_t x, uint32_t y) {
    uint32_t config = 0, address = 0, location = 0;
    phys_t at = mmu_virt_to_phys(cursor_image);
    display_cursor_arrow(cursor_image);
    (void)ccache_flush_range(at, sizeof cursor_image);
    int rc = dc8200_cursor_show(at, x, y);
    dc8200_cursor_read(&config, &address, &location);
    kprintf("display: cursor 32x32 at %u,%u (rc %d): config %08x, address %08x %s, "
            "location %08x %s\n",
            x, y, rc, config, address, address == (uint32_t)at ? "(ours)" : "(NOT ours)", location,
            location == (x | (y << 16)) ? "(as set)" : "(NOT as set)");
}

/* The overlay's test image: 128×128 ARGB8888, in the kernel's image for the
 * same reason as the cursor's. */
#define OVERLAY_SIDE 128u
static uint32_t overlay_image[OVERLAY_SIDE * OVERLAY_SIDE] __attribute__((aligned(4096)));
#define DEBUG_COUNTERS 32u
#define SWEEP_FRAMES 10u
#define FRAME_WAIT_NS 50000000ull /* a 60 Hz frame is 16.7 ms; three of them, then give up */

/* Waits for display 0's next frame boundary; false when none came. */
static bool wait_for_a_frame(void) {
    uint64_t until = timer_ns() + FRAME_WAIT_NS;
    dc8200_arm_vsync();
    while (!dc8200_vsync_seen()) {
        if (timer_ns() > until) {
            return false;
        }
    }
    return true;
}

/* Every debug counter, before and after two frames: the selects that read
 * non-zero, as `select=value(+change)`. Which one, if any, counts what the
 * planes fetch is what the comparison across `minikern.hdmioverlay`'s
 * steps is for. */
static void sweep_the_debug_counters(const char *step) {
    uint32_t before[DEBUG_COUNTERS], after;
    char line[512];
    size_t n = kfmt_snprintf(line, sizeof line, "display: counters %s:", step);
    (void)wait_for_a_frame(); /* whole frames only: the window starts at a boundary */
    for (uint32_t s = 0; s < DEBUG_COUNTERS; s++) {
        before[s] = dc8200_debug_counter(s);
    }
    for (uint32_t f = 0; f < SWEEP_FRAMES; f++) {
        (void)wait_for_a_frame();
    }
    for (uint32_t s = 0; s < DEBUG_COUNTERS && n < sizeof line - 32u; s++) {
        after = dc8200_debug_counter(s);
        if (after != 0u || before[s] != 0u) {
            n += kfmt_snprintf(line + n, sizeof line - n, " %u=%u(%d)", s, after, (int)(after - before[s]));
        }
    }
    kprintf("%s\n", line);
}

/* A plane's 128-byte bursts for one frame of `width`×`height` 32-bit
 * pixels: whole bursts per line. */
static uint32_t bursts_for(uint32_t width, uint32_t height) {
    return (width * 4u + DC8200_BURST_BYTES - 1u) / DC8200_BURST_BYTES * height;
}

/* The overlay's fetch per frame against what its source should cost, over
 * SWEEP_FRAMES whole frames — the evidence, short of a monitor, that the
 * controller reads overlay 0 from our image at our size. */
/* A per-frame count against what it should be, within 2 %: a window of
 * whole frames still catches a burst or two either side of its edges
 * (measured 510 for 512, 64,803 for 64,800). Nothing expected means none. */
static bool count_matches(uint32_t got, uint32_t want) {
    return want == 0u ? got == 0u : got * 50u >= want * 49u && got * 50u <= want * 51u;
}

static bool count_the_fetches(const char *step, uint32_t width, uint32_t height, const struct fb_mode *screen) {
    uint32_t pixels0, primary0, overlay0, frames, frame_pixels = screen->width * screen->height;
    uint32_t overlay, primary, want_overlay = bursts_for(width, height),
                                want_primary = bursts_for(screen->width, screen->height);
    (void)wait_for_a_frame();
    pixels0 = dc8200_debug_counter(DC8200_COUNT_OUTPUT_PIXELS);
    primary0 = dc8200_debug_counter(DC8200_COUNT_PRIMARY_BURSTS);
    overlay0 = dc8200_debug_counter(DC8200_COUNT_OVERLAY0_BURSTS);
    for (uint32_t f = 0; f < SWEEP_FRAMES; f++) {
        (void)wait_for_a_frame();
    }
    frames = (dc8200_debug_counter(DC8200_COUNT_OUTPUT_PIXELS) - pixels0 + frame_pixels / 2u) / frame_pixels;
    frames = frames == 0u ? 1u : frames;
    overlay = (dc8200_debug_counter(DC8200_COUNT_OVERLAY0_BURSTS) - overlay0) / frames;
    primary = (dc8200_debug_counter(DC8200_COUNT_PRIMARY_BURSTS) - primary0) / frames;
    bool ok = count_matches(overlay, want_overlay) && count_matches(primary, want_primary);
    kprintf("display: overlay %s fetched %u bursts a frame (%u expected), the primary %u (%u expected), "
            "over %u frames: %s\n",
            step, overlay, want_overlay, primary, want_primary, frames, ok ? "as expected" : "NOT as expected");
    return ok;
}

/* One overlay step: shown (or hidden when `out` is 0), two frames let pass,
 * the registers read back, the underflow flag, then the counters. */
static bool overlay_step(const char *step, uint32_t side, uint32_t out, const struct fb_mode *screen) {
    uint32_t r[DC8200_OVERLAY_READBACK];
    struct dc8200_overlay o = {mmu_virt_to_phys(overlay_image), OVERLAY_SIDE * 4u, side, side, 64u, 64u, out, out, 0};
    int rc = out != 0u ? dc8200_overlay_show(&o) : KERR_OK;
    if (out == 0u) {
        dc8200_overlay_hide();
    }
    bool frames = wait_for_a_frame() && wait_for_a_frame();
    dc8200_overlay_read(r);
    kprintf("display: overlay %s (rc %d, frames %s, underflow %s): config %08x address %08x size %08x "
            "from %08x to %08x scale %08x factors %08x %08x\n",
            step, rc, frames ? "yes" : "NO", dc8200_underflow() ? "YES" : "no", r[0], r[1], r[2], r[3], r[4],
            r[5], r[6], r[7]);
    sweep_the_debug_counters(step);
    return count_the_fetches(step, out != 0u ? side : 0u, side, screen);
}

/* `minikern.hdmioverlay`: overlay 0 on display 0 — off, at 1:1, scaled
 * 2×, hidden again — with the debug counters swept at each step. No monitor
 * sees it; the counters and the read-back are the evidence there is. */
static void try_the_overlay(const struct fb_mode *screen) {
    display_overlay_pattern(overlay_image, OVERLAY_SIDE);
    (void)ccache_flush_range(mmu_virt_to_phys(overlay_image), sizeof overlay_image);
    sweep_the_debug_counters("off");
    uint32_t ok = 0;
    ok += overlay_step("1:1", OVERLAY_SIDE, OVERLAY_SIDE, screen) ? 1u : 0u;
    ok += overlay_step("2x", OVERLAY_SIDE, 2u * OVERLAY_SIDE, screen) ? 1u : 0u;
    ok += overlay_step("64-to-256", OVERLAY_SIDE / 2u, 2u * OVERLAY_SIDE, screen) ? 1u : 0u;
    ok += overlay_step("hidden", OVERLAY_SIDE, 0u, screen) ? 1u : 0u;
    kprintf("display: overlay fetches: %u of 4 steps as expected\n", ok);
}

/* Shows a program's overlay; with `minikern.overlaycheck`, also counts the
 * controller's fetches of it over ten frames — the board suite's evidence,
 * since no monitor sees it. */
static int show_program_overlay(phys_t image, const struct fb_overlay *o) {
    struct dc8200_overlay d = {image, o->stride, o->width, o->height, o->x, o->y, o->out_width, o->out_height, 0};
    struct fb_mode screen;
    phys_t base;
    (void)ccache_flush_range(image, (uint64_t)o->stride * o->height);
    int rc = dc8200_overlay_show(&d);
    program_overlay.image = rc == KERR_OK ? image : 0u;
    program_overlay.bytes = rc == KERR_OK ? (uint64_t)o->stride * o->height : 0u;
    /* Kept, not printed: a cursor moves the overlay every frame, and a printed
     * line costs about 7 ms of the console's 115200 baud (displayd, 2026-12-21). */
    klog_kept("display: overlay from a program: %ux%u at %u,%u shown as %ux%u (rc %d)\n", o->width, o->height,
              o->x, o->y, o->out_width, o->out_height, rc);
    if (rc == KERR_OK && cmdline_has(boot_cmdline, "minikern.overlaycheck") && fbdev_memory(&base, &screen) == KERR_OK) {
        (void)count_the_fetches("from a program", o->width, o->height, &screen);
    }
    return rc;
}

static void hide_program_overlay(void) {
    dc8200_overlay_hide();
    program_overlay.image = 0u;
    program_overlay.bytes = 0u;
    klog_kept("display: overlay from a program taken down\n");
}

static const struct fbdev_overlay_port program_overlay_port = {show_program_overlay, hide_program_overlay};

/* A program's cursor (MINIKERN_FBIO_CURSOR_*): its picture into the kernel's
 * cursor image (below 4 GiB, as the controller needs), cleaned out of the
 * cache, and shown where the cursor last was. */
static uint32_t program_cursor_x, program_cursor_y;

static int program_cursor_image(const uint32_t *argb) {
    phys_t at = mmu_virt_to_phys(cursor_image);
    for (uint32_t i = 0; i < CURSOR_PIXELS; i++) {
        cursor_image[i] = argb[i];
    }
    (void)ccache_flush_range(at, sizeof cursor_image);
    return dc8200_cursor_show(at, program_cursor_x, program_cursor_y);
}

static int program_cursor_move(uint32_t x, uint32_t y) {
    program_cursor_x = x, program_cursor_y = y;
    return dc8200_cursor_move(x, y);
}

static const struct fbdev_cursor_port program_cursor_port = {program_cursor_image, program_cursor_move,
                                                             dc8200_cursor_hide};

/* `minikern.hdmiflip=<n>`: a copy of the frame, past the caches as the
 * controller reads it, for the display to flip to and back n times, from
 * `minikern.hdmiflipat=<s>` seconds of uptime (at once without it). Kept
 * after the test: it is 8 MiB at most and only a test boot makes it. */
static void start_the_flip_test(const struct fb_mode *fb, uint32_t flips) {
    static struct dma_mem copy;
    struct dma_request want = {.name = "display_flip_test", .one_run = true};
    phys_t base = 0;
    struct fb_mode mode;
    int rc = fbdev_memory(&base, &mode);
    want.bytes = (uint64_t)fb->stride * fb->height;
    rc = rc != KERR_OK || copy.area != NULL ? rc : dma_alloc(&want, &copy);
    if (rc == KERR_OK) {
        const uint64_t *from = mmu_phys_to_virt(base);
        uint64_t *to = copy.cpu;
        for (uint64_t i = 0; i < want.bytes / sizeof *to; i++) {
            to[i] = from[i];
        }
        dma_publish();
        rc = display_jh7110_flip_test(dma_address(&copy, 0), flips,
                                      cmdline_number(boot_cmdline, "minikern.hdmiflipat", 0) *
                                          1000000000ull);
    }
    kprintf("display: flip test of %u flips %s (rc %d)\n", flips,
            rc == KERR_OK ? "started" : "NOT started", rc);
}

/* Once HDMI is started: the beat that flushes the frame and watches the
 * hot-plug line, the overlay port, and what the command line asks to try. */
static void keep_the_display_going(const struct fb_mode *fb) {
    if (timer_add_housekeeping_every(refresh_display_from_beat, DISPLAY_REFRESH_NS) != KERR_OK) {
        kprintf("display: no beat for the refresh and the hot-plug watcher\n");
    }
    fbdev_set_flush_port(display_jh7110_refresh_range);
    fbdev_set_overlay_port(&program_overlay_port);
    fbdev_set_cursor_port(&program_cursor_port);
    if (cmdline_has(boot_cmdline, "minikern.hdmicursor")) {
        show_the_cursor(fb->width / 2u, fb->height / 2u);
    }
    if (cmdline_has(boot_cmdline, "minikern.hdmioverlay")) {
        try_the_overlay(fb);
    }
    if (cmdline_has(boot_cmdline, "minikern.hdmiflip")) {
        start_the_flip_test(fb, (uint32_t)cmdline_number(boot_cmdline, "minikern.hdmiflip", 600));
    }
    if (cmdline_has(boot_cmdline, "minikern.hdmicycle")) {
        (void)display_jh7110_cycle_test(
            (uint32_t)cmdline_number(boot_cmdline, "minikern.hdmicycle", 10));
    }
}

/* `minikern.hdmi=<width>x<height>`: `/dev/fb0` on the board's HDMI output
 * (ROADMAP §10). The framebuffer must have the same size — given by
 * `minikern.vfb`, or made for the HDMI mode when that is absent. */
static bool start_hdmi(const struct fdt *fdt) {
    phys_t base = 0;
    struct fb_mode fb, want;
    size_t len = 0;
    const char *spec = hdmi_spec(&len);
    if (spec == NULL || hdmi_mode(fdt, spec, len, &want) != KERR_OK ||
        fbdev_memory(&base, &fb) != KERR_OK) {
        return false;
    }
    if (fb.width != want.width || fb.height != want.height) {
        kprintf("display: minikern.hdmi=%.*s refused: /dev/fb0 is %ux%u\n", (int)len, spec,
                fb.width, fb.height);
        return false;
    }
    /* `minikern.hdmimode=hdmi`: HDMI mode and an AVI infoframe, for a TV
     * that wants them; DVI otherwise, which every monitor takes. */
    inno_hdmi_use_hdmi_mode(cmdline_equals(boot_cmdline, "minikern.hdmimode", "hdmi"));
    display_jh7110_pixel_clock_from_divider(
        cmdline_equals(boot_cmdline, "minikern.hdmiclk", "divider"));
    display_jh7110_dark_without_monitor(cmdline_has(boot_cmdline, "minikern.unplugdark"));
    display_jh7110_ignore_the_monitor(cmdline_has(boot_cmdline, "minikern.nomonitor"));
    if (!cmdline_has(boot_cmdline, "minikern.nologo")) {
        show_the_boot_screen(base, &fb);
    }
    if (display_jh7110_start(fdt, base, fb.width, fb.height, fb.stride) == KERR_OK) {
        keep_the_display_going(&fb);
    }
    return true; /* configured, whether or not a monitor shows it yet */
}

/* /dev/dri/card1, the display card (E2.7): there whenever HDMI is
 * configured, with /dev/fb0's owner and mode. */
static void install_the_display_card(const struct device_owner *video) {
    static const struct kms_display_ports display = {display_jh7110_kms_card, display_jh7110_show,
                                                     display_jh7110_console, display_jh7110_flip_pending,
                                                     display_jh7110_vsyncs};
    int rc = kmsdev_install(&display, video);
    if (rc != KERR_OK) {
        kprintf("display: /dev/dri/card1 could not be installed (rc %d)\n", rc);
    }
}

#define VIDEO_GID 39u /* the `video` group's id on Fedora; `minikern.videogid` overrides */

/* What hibernating asks of the board: the vsync handler writes memory, so it
 * is held through the snapshot; the machine goes off or reboots by SBI. */
static void quiet_for_the_snapshot(void) {
    virtualvsync_quiet(true);
    display_vsync_hold(true);
}

/* The interrupt is let go only for a display a monitor shows: the virtual
 * output's is held for as long as it stands in. */
static void wake_after_the_snapshot(void) {
    if (!display_jh7110_virtual()) {
        display_vsync_hold(false);
    }
    virtualvsync_quiet(false);
}

static uint64_t booted_on; /* the boot hart's id */

static uint32_t boot_hart_index(void) {
    for (uint32_t i = 0; i < smp_hart_count(); i++) {
        if (smp_hart(i)->id == booted_on) {
            return i;
        }
    }
    return 0u;
}

/* Parked harts, started again through the path they took at boot. */
static void restart_harts(uint64_t indices) {
    uint64_t satp;
    __asm__ volatile("csrr %0, satp" : "=r"(satp));
    for (uint32_t i = 0; i < smp_hart_count(); i++) {
        if ((indices >> i & 1u) != 0u &&
            sbi_hart_start(smp_hart(i)->id, mmu_virt_to_phys((const void *)_secondary_start), satp) != 0) {
            kprintf("hibernate: hart %llu would not start again\n", (unsigned long long)smp_hart(i)->id);
        }
    }
}

/* First thing in a restored kernel (hibernate.h): this hart as it was set up
 * at boot, the clock going on from the snapshot, the interrupt controller's
 * enables, which the reboot reset, given back. */
static void resumed_from_an_image(uint64_t snapshot_ns) {
    trap_init_cpu();
    fp_enable();
    timer_continue_from(snapshot_ns);
    vdso_note_offset(timer_counter_offset()); /* the clocks programs read themselves go on from the same time */
    timer_init_cpu();
    plic_this_hart_takes_externals(smp_this_hart());
    irq_enable_registered();
    kprintf("hibernate: **restored**; the clock goes on from %llu ms\n",
            (unsigned long long)(snapshot_ns / 1000000u));
}

#define PMIC_BUS_PATH "/soc/i2c@12050000"
#define PMIC_I2C_ADDRESS 0x36u
#define PMIC_OUTPUT_ENABLE_REG 0x11u

/* **The PMIC's bus set up again, by a read** — nothing is written to the
 * PMIC. The firmware's reboot talks to the PMIC over this controller, and it
 * relies on a kernel having set it up: a restored kernel that had not, asked
 * to reboot, left the firmware saying "cannot read pmic power register" and
 * the board hanging (S1.6, round 2). */
static void say_the_pmic_bus_is_ready(const struct fdt *fdt) {
    struct i2c_dw bus;
    uint8_t enables = 0;
    int rc = i2c_dw_init(&bus, fdt, PMIC_BUS_PATH);
    rc = rc != KERR_OK ? rc : i2c_dw_read_u8(&bus, PMIC_I2C_ADDRESS, PMIC_OUTPUT_ENABLE_REG, &enables);
    kprintf("hibernate: PMIC bus %s (rc %d, outputs %02x)\n", rc == KERR_OK ? "ready" : "NOT ready", rc,
            enables);
}

/* USB in a restored kernel (Matt, 2026-12-23: hibernation with the keyboard
 * and mouse on USB): the controller from nothing, then the keyboards and
 * mice found again for the /dev/hid that is still there. Nothing when USB
 * was not running at the snapshot. */
static void restart_usb_after_a_restore(void) {
    int rc;
    if (!xhci_running()) {
        return;
    }
    for (uint32_t device = 0; device < XHCI_DEVICES; device++) {
        take_from_the_other_drivers(device); /* the sound, the camera, Bluetooth, Wi-Fi: each as if pulled out */
    }
    rc = xhci_restart();
    kprintf("hibernate: usb controller %s (rc %d)\n", rc == KERR_OK ? "restarted" : "NOT restarted", rc);
    if (rc == KERR_OK) {
        rc = hiddev_restart();
        kprintf("hibernate: keyboards and mice %s (rc %d)\n", rc == KERR_OK ? "found again" : "NOT found again", rc);
        for (uint32_t device = 0, count = xhci_enumerate_all(); device < count; device++) {
            offer_to_the_other_drivers(device); /* and as if plugged in again */
        }
        for (uint32_t n = 0, lost = usbdisk_restart(); n < USBDISK_MAX; n++) {
            if ((lost & (1u << n)) != 0) {
                kprintf("hibernate: the usb disk %s is not there any more\n", usb_disk_name[n]);
                put_a_usb_disk_away(n);
            }
        }
    }
}

/* What a restored kernel starts again, each said with its outcome: the
 * disk, the network, the thermal sensor, the display and USB, as they were. */
static void restart_devices_after_a_restore(void) {
    struct fdt fdt;
    int rc = nvme_restart();
    kprintf("hibernate: nvme %s (rc %d)\n", rc == KERR_OK ? "restarted" : "NOT restarted", rc);
    if (fdt_open(&fdt, (const void *)(uintptr_t)restore_dtb, FDT_MAX_BYTES) != KERR_OK) {
        kprintf("hibernate: no device tree to restart the rest from\n");
        return;
    }
    say_the_pmic_bus_is_ready(&fdt);
    rc = dwmac_restart(&fdt);
    kprintf("hibernate: network %s (rc %d)\n", rc == KERR_OK ? "restarted" : "not restarted", rc);
    rc = temp_jh7110_init(&soc_temp, &fdt, "/soc/temperature-sensor@120e0000");
    kprintf("hibernate: thermal sensor %s (rc %d)\n", rc == KERR_OK ? "restarted" : "NOT restarted", rc);
    rc = display_jh7110_restart(&fdt);
    kprintf("hibernate: display %s (rc %d)\n", rc == KERR_OK ? "restarted" : "not restarted", rc);
    restart_usb_after_a_restore();
}

/* Whether `name` begins with `prefix`. */
static bool named_like(const char *name, const char *prefix) {
    uint32_t i = 0;
    while (prefix[i] != '\0' && name[i] == prefix[i]) {
        i++;
    }
    return prefix[i] == '\0';
}

/* Whether any volume on an SD card or the eMMC (mmcblk*) is mounted. */
static bool a_card_is_mounted(void) {
    for (uint32_t i = 0; i < disk_volume_count(); i++) {
        const struct volinfo *v = disk_volume_info(i);
        bool ro = false;
        if (v != NULL && named_like(v->name, "mmcblk") && volumes_mount_point_of(i, &ro) != NULL) {
            return true;
        }
    }
    return false;
}

/* Matt's rule for S1.6 (2026-12-21, option b): only NVMe hibernates — the
 * image is on ROOT, which must be on the NVMe drive — and not while an SD
 * card is in use, which a restored kernel does not start again. USB no
 * longer stands in the way (Matt, 2026-12-23): it is started again
 * (restart_usb_after_a_restore). */
static int may_hibernate_now(const char **why) {
    const struct volinfo *root = disk_volume_info(disk_root_volume());
    if (root == NULL || !named_like(root->name, "nvme")) {
        *why = "the root (and the image) is not on NVMe";
        return KERR_NOTSUP;
    }
    if (a_card_is_mounted()) {
        *why = "an SD card is mounted";
        return KERR_BUSY;
    }
    return KERR_OK;
}

static uint32_t shrink_the_caches(uint32_t pages);

/* Hibernation's port: every clean page of the file cache and the page cache back to the allocator. */
static void give_up_the_caches_for_the_image(void) {
    uint32_t freed = shrink_the_caches(UINT32_MAX);
    klog_kept("hibernate: the caches gave back %u pages\n", freed);
}

static const struct hibernate_ports hibernation_ports = {
    quiet_for_the_snapshot, wake_after_the_snapshot, sbi_shutdown,   sbi_reboot,
    boot_hart_index,        restart_harts,           resumed_from_an_image,
    restart_devices_after_a_restore, pvrdev_release,  may_hibernate_now,
    give_up_the_caches_for_the_image};

/* `minikern.hibtest=<s>`: at s seconds of uptime, a test hibernation to
 * `/hibernate` that writes the image and lets everything go again (S1.4) —
 * or, with `minikern.hibreboot`, reboots to be restored (S1.5). */
static void hibernate_test_thread(void *arg) {
    uint64_t at = (uint64_t)(uintptr_t)arg * 1000000000ull;
    int rc;
    while (timer_ns() < at) {
        (void)sched_sleep_until(at);
    }
    rc = hibernate("/hibernate", cmdline_has(boot_cmdline, "minikern.hibreboot") ? HIB_AFTER_REBOOT : HIB_AFTER_TEST);
    kprintf("hibernate: test %s (rc %d); /proc/hibernate says how\n",
            rc == KERR_OK ? "done" : "REFUSED", rc);
}

/* The ports, `/proc/hibernate`, and the test when the command line asks. */
static void install_hibernation(void) {
    uint64_t at = cmdline_number(boot_cmdline, "minikern.hibtest", 0);
    hibernate_set_ports(&hibernation_ports);
    hibernate_store_raw(cmdline_has(boot_cmdline, "minikern.hibraw"));
    syspower_install();
    if (procfs_add("/proc/hibernate", hibernate_file) != KERR_OK) {
        kprintf("hibernate: /proc/hibernate could not be registered\n");
    }
    if (at != 0u &&
        sched_start_kernel_thread("hibernate_test", hibernate_test_thread, (void *)(uintptr_t)at, 0) != KERR_OK) {
        kprintf("hibernate: the test thread could not start\n");
    }
}

#define FREEZETEST_BEAT_NS 100000000ull

/* `/proc/freezer` always; with `minikern.freezetest=<n>`, the freezer cycled
 * n times from `minikern.freezetestat=<s>` seconds of uptime (S1.3), on a
 * beat of its own that a boot without the option never pays for. */
static void start_the_freezer_test_if_asked(void) {
    uint32_t cycles = (uint32_t)cmdline_number(boot_cmdline, "minikern.freezetest", 0);
    if (procfs_add("/proc/freezer", freezetest_file) != KERR_OK) {
        kprintf("freezer: /proc/freezer could not be registered\n");
    }
    if (cycles == 0u) {
        return;
    }
    freezetest_arm(cycles, cmdline_number(boot_cmdline, "minikern.freezetestat", 60) * 1000000000ull);
    if (timer_add_housekeeping_every(freezetest_beat, FREEZETEST_BEAT_NS) != KERR_OK) {
        kprintf("freezer: no beat for the test\n");
    }
}

/* ── the display's mode, changed while it runs (Matt, 2026-12-24) ────────── */

/* With HDMI the frame's pages are taken for the largest mode, whatever the
 * first one is: a mode change then moves no memory (fbdev_set_room). */
static void reserve_room_for_the_largest_mode(void) {
    uint32_t count = 0;
    const struct display_timing *largest = display_modes(&count);
    size_t len = 0;
    if (count != 0 && hdmi_spec(&len) != NULL) {
        fbdev_set_room((uint64_t)largest->hactive * largest->vactive * 4u);
    }
}

/* The display driven at another mode: /dev/fb0 becomes that size (nobody
 * may hold it: the desktop is stopped first) and the output is frozen, set
 * and shown again. KERR_BUSY while /dev/fb0 or the display card is held,
 * KERR_NOTSUP for a mode the transmitter has no settings for. */
static int switch_the_display_mode(const char *spec, size_t len) {
    struct fdt fdt;
    struct fb_mode mode, now;
    phys_t base = 0;
    int rc = fbinfo_parse_mode(spec, len, &mode);
    if (rc != KERR_OK || display_mode_cea(mode.width, mode.height) == NULL) {
        return KERR_NOTSUP;
    }
    if (kmsdev_clients() != 0 || fdt_open(&fdt, (const void *)(uintptr_t)restore_dtb, FDT_MAX_BYTES) != KERR_OK) {
        return KERR_BUSY;
    }
    rc = fbdev_set_mode(&mode);
    rc = rc != KERR_OK ? rc : fbdev_memory(&base, &now);
    rc = rc != KERR_OK ? rc : display_jh7110_set_mode(&fdt, base, now.width, now.height, now.stride);
    kprintf("display: mode %ux%u %s (rc %d)\n", mode.width, mode.height, rc == KERR_OK ? "set" : "NOT set", rc);
    return rc;
}

/* `/proc/display` written: "mode 1920x1080" changes the mode; anything else
 * is displaypause's ("unplug", "plug"). */
static int32_t display_written(const char *text, uint32_t n) {
    static const char word[] = "mode ";
    uint32_t len = n;
    if (n <= sizeof word - 1u || !named_like(text, word)) {
        return displaypause_write(text, n);
    }
    while (len > sizeof word - 1u && (text[len - 1u] == '\n' || text[len - 1u] == ' ')) {
        len--;
    }
    return switch_the_display_mode(text + sizeof word - 1u, len - (sizeof word - 1u)) == KERR_OK ? (int32_t)n : KERR_INVAL;
}

/* `/proc/display` read: the driver's status, then the modes there are and
 * what the monitor prefers, for whoever offers the choice. */
static uint32_t display_status(char *out, uint32_t room) {
    uint32_t at = display_jh7110_status(out, room), count = 0;
    const struct display_timing *m = display_modes(&count);
    char modes[64] = "";
    size_t used = 0;
    for (uint32_t i = 0; i < count && used + 12u < sizeof modes; i++) {
        used += kfmt_snprintf(modes + used, sizeof modes - used, "%s%ux%u", i == 0 ? "" : " ", m[i].hactive, m[i].vactive);
    }
    if (at + 96u < room) {
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "modes: %s\npreferred: %s\nvirtual_vsyncs: %llu\n", modes,
                                      monitor_prefers, (unsigned long long)virtualvsync_made());
    }
    return at;
}

/* The video unit's frames on the display controller's scaling plane: the
 * largest picture of the film's shape the screen holds, centred. */
static int video_show(uint64_t luma, uint64_t chroma, uint32_t stride, uint32_t width, uint32_t height) {
    struct fb_mode mode;
    phys_t base = 0;
    struct dc8200_overlay o = {.image = luma, .chroma = chroma, .stride = stride, .width = width, .height = height};
    if (fbdev_memory(&base, &mode) != KERR_OK) {
        return KERR_NODEV;
    }
    o.out_width = mode.width, o.out_height = (uint32_t)((uint64_t)mode.width * height / width);
    if (o.out_height > mode.height) {
        o.out_height = mode.height, o.out_width = (uint32_t)((uint64_t)mode.height * width / height);
    }
    o.x = (mode.width - o.out_width) / 2u, o.y = (mode.height - o.out_height) / 2u;
    return dc8200_overlay_show(&o);
}

static void video_next(uint64_t luma, uint64_t chroma) {
    dc8200_overlay_next(luma, chroma);
}

static const struct vpu_screen video_screen = {video_show, video_next, dc8200_overlay_hide};

/* The display's listener. Programs on the display are paused while the
 * monitor is away only with `minikern.unplugdark` (E2.13, as it was): by
 * default the virtual output stands in and they draw on. */
static void monitor_came_or_went(bool present) {
    if (cmdline_has(boot_cmdline, "minikern.unplugdark")) {
        displaypause_monitor(present);
    }
}

static const struct virtualvsync_ports timer_vsyncs = {display_jh7110_virtual, display_vsync_period_ns,
                                                       display_vsync_virtual};

/* `/proc/display`, which root may write "unplug" or "plug" to (a test of what
 * a cable does), `/proc/displaypause`, and the programs on the display paused
 * while the monitor is away (E2.13). */
static void install_the_display_files(void) {
    bool ok = procfs_add("/proc/display", display_status) == KERR_OK;
    ok = ok && procfs_add_writer("/proc/display", display_written) == KERR_OK;
    ok = ok && procfs_add("/proc/displaypause", displaypause_status) == KERR_OK;
    if (!ok) {
        kprintf("display: /proc/display or /proc/displaypause could not be registered\n");
    }
    displaypause_set_pretend(display_jh7110_pretend);
    display_jh7110_set_monitor_listener(monitor_came_or_went);
    if (virtualvsync_start(&timer_vsyncs) != KERR_OK) {
        kprintf("display: the virtual output's vsync thread could not be started\n");
    }
}

/* The display stack: the framebuffer, then — when asked — HDMI.
 *
 * `/dev/fb0` is root's and the `video` group's, 0660, as on Linux: any
 * process that can open it can read the screen and draw over it. */
static void bring_up_display(uint64_t dtb) {
    struct fdt fdt;
    struct fb_mode mode;
    struct device_owner video = {
        0660u, 0u, (uint32_t)cmdline_number(boot_cmdline, "minikern.videogid", VIDEO_GID)};
    int rc;
    bool tree = fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) == KERR_OK;
    install_the_display_files();
    if (tree) {
        vpudev_install(&fdt);
        jpudev_install(&fdt);
        (void)procfs_add("/proc/jpu", jpudev_status);
        (void)procfs_add("/proc/jputest", jpudev_selftest_file);
        (void)jpudev_node_install(&video);
        if (cmdline_has(boot_cmdline, "minikern.jputest")) {
            (void)jpudev_selftest();
        }
        vpu_pictures_set_screen(&video_screen);
        (void)vpu_node_install(&video);
    }
    start_the_freezer_test_if_asked();
    install_hibernation();
    if (framebuffer_mode(tree ? &fdt : NULL, &mode) != KERR_OK) {
        return;
    }
    reserve_room_for_the_largest_mode();
    rc = fbdev_install(&mode, &video);
    if (rc != KERR_OK) {
        kprintf("fb: /dev/fb0 %ux%u could not be installed (rc %d)\n", mode.width, mode.height, rc);
        return;
    }
    if (tree && start_hdmi(&fdt)) {
        install_the_display_card(&video);
    }
}

/* Keeps the extremes current when nobody is reading.
 *
 * **The peak is the number the operator wants**, and it happens while the
 * board is busy rather than while something is asking about it. A reader
 * that samples every few seconds sees neither the spike nor the recovery,
 * so the kernel takes the readings and the reader collects the extremes. */
/* The chip's random-number block (plan K11.2): once a second a 256-bit number, when it has one, goes into the
 * kernel's pool with the interrupts' timings. */
static struct trng_jh7110 soc_trng;

static void take_a_random_number_from_beat(void) {
    uint32_t number[TRNG_WORDS];
    if (trng_jh7110_take(&soc_trng, number)) {
        entropy_add_hardware(number, TRNG_WORDS);
    }
    for (uint32_t i = 0; i < TRNG_WORDS; i++) {
        number[i] = 0; /* not left on the stack */
    }
}

/* `/proc/trng`: whether the block is there and what it has given. */
static uint32_t trng_file(char *out, uint32_t room) {
    return (uint32_t)kfmt_snprintf(out, room, "present: %s\nnumbers: %llu\nwords_into_the_pool: %llu\nreseeds: %llu\nnot_ready: %llu\n",
                                   soc_trng.regs != NULL ? "yes" : "no", (unsigned long long)soc_trng.numbers,
                                   (unsigned long long)entropy_hardware_words(), (unsigned long long)soc_trng.reseeds,
                                   (unsigned long long)soc_trng.not_ready);
}

/* `/proc/allocator`: the frame allocator's own lock (plan K4.3, step 4a). `collisions` is two harts inside at
 * once, which the lock makes impossible: anything but 0 is a fault of the lock. */
static uint32_t allocator_file(char *out, uint32_t room) {
    uint64_t takes = 0, waits = 0;
    uint64_t served = 0, declined = 0;
    mem_allocator_lock_counts(&takes, &waits);
    uspace_space_lock_counts(&served, &declined);
    return (uint32_t)kfmt_snprintf(out, room,
                                   "takes: %llu\nwaits: %llu\ncollisions: %u\nfree_pages: %u\n"
                                   "faults_without_the_kernel_lock: %llu\nfaults_declined: %llu\n",
                                   (unsigned long long)takes, (unsigned long long)waits, mem_allocator_collisions(),
                                   mem_free_pages_count(), (unsigned long long)served, (unsigned long long)declined);
}

/* The random-number block found and begun; without one the pool has the timings alone, as before. */
static void start_the_random_number_block(const struct fdt *fdt) {
    int rc = trng_jh7110_init(&soc_trng, fdt);
    (void)procfs_add("/proc/trng", trng_file);
    (void)procfs_add("/proc/allocator", allocator_file);
    if (rc != KERR_OK) {
        kprintf("trng: no random-number block (rc %d): the pool has the interrupts' timings alone\n", rc);
        return;
    }
    (void)timer_add_housekeeping_every(take_a_random_number_from_beat, 1000000000ull);
    kprintf("trng: the chip's random-number block feeds the pool\n");
}

/* The chip's crypto engine (plan K11.2). At boot it is asked three things whose answers are published (SHA-256 of
 * "abc", of 64 bytes, and the AES-128 example of FIPS 197); what it answered is kept for `/proc/hwcrypto`. An engine
 * that answered any of them wrongly is not used. */
static struct crypto_jh7110 soc_crypto;
static bool crypto_answers_right;
static uint8_t crypto_trial[65536];

static bool the_engine_hashes_as_the_processors_do(const void *data, size_t len) {
    uint8_t ours[SHA256_DIGEST], its[SHA256_DIGEST] = {0};
    sha256(data, len, ours);
    return crypto_jh7110_hash(&soc_crypto, CRYPTO_HASH_SHA256, data, len, its, 8) == KERR_OK && sha256_equal(ours, its) != 0;
}

static bool the_engine_encrypts_the_published_block(void) {
    static const uint8_t want[16] = {0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30, 0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a};
    uint8_t key[16], block[16];
    int rc;
    for (uint32_t i = 0; i < 16u; i++) {
        key[i] = (uint8_t)i;
        block[i] = (uint8_t)(i * 0x11u);
    }
    rc = crypto_jh7110_aes_begin(&soc_crypto, key, sizeof key, CRYPTO_AES_ECB, false, NULL);
    rc = rc == KERR_OK ? crypto_jh7110_aes_blocks(&soc_crypto, block, block, 1) : rc;
    crypto_jh7110_aes_end(&soc_crypto);
    return rc == KERR_OK && __builtin_memcmp(block, want, sizeof want) == 0;
}

/* `/proc/trapcost`: cycles of one system call between the marks along its way (arch/riscv/trap.c).
 * `echo 173 > /proc/trapcost` counts that call from zero; `echo off` stops. */
static uint32_t trapcost_file(char *out, uint32_t room) {
    static const char *const part[11] = {"out_of_the_handler_and_back_in", "leaving_user_noted", "lockless_ways_asked", "lock_taken", "entry_checked",
                                        "the_call_itself", "way_back", "entering_user_noted", "lock_given", "of_the_first_from_the_way_out_to_the_next_entry", "back_in_the_handlers_caller"};
    uint64_t sums[11], calls = 0;
    uint32_t at;
    trap_cost_read(sums, &calls);
    {
        uint64_t answers = 0, readings = 0;
        timer_quick_counts(&answers, &readings);
        at = (uint32_t)kfmt_snprintf(out, room, "time_from_the_cycles: %llu\ntime_from_the_firmware: %llu\n", (unsigned long long)answers,
                                     (unsigned long long)readings);
    }
    at += (uint32_t)kfmt_snprintf(out + at, room - at, "calls: %llu\ncycles_of_a_time_read: %llu\ntimer_ticks_of_1000_cycle_reads: %llu\ntimer_ticks_of_1000_additions: %llu\ntimer_hz: %llu\n",
                                 (unsigned long long)calls, (unsigned long long)trap_cost_of_a_time_read(),
                                 (unsigned long long)trap_ticks_of_a_thousand_cycle_reads(),
                                 (unsigned long long)trap_ticks_of_a_thousand_additions(), (unsigned long long)timer_frequency());
    for (uint32_t i = 0; i < 11u && calls != 0u; i++) {
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "%s: %llu\n", part[i], (unsigned long long)(sums[i] / calls));
    }
    {
        uint64_t one = 0, all = 0, passed = 0;
        sched_poke_counts(&one, &all, &passed);
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "pokes: of_one %llu of_all %llu passed_on %llu missed %u\n", (unsigned long long)one,
                                      (unsigned long long)all, (unsigned long long)passed, sched_missed_pokes());
    }
    {
        uint64_t points[32];
        trap_cost_points(points);
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "points:");
        for (uint32_t i = 0; i < 32u && calls != 0u; i++) {
            if (points[i] != 0u) {
                at += (uint32_t)kfmt_snprintf(out + at, room - at, " %u=%llu", i, (unsigned long long)(points[i] / calls));
            }
        }
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "\n");
    }
    at += (uint32_t)kfmt_snprintf(out + at, room - at, "page_fences: %llu\n", (unsigned long long)mmu_page_fences());
    {
        uint64_t answered = 0, kept = 0;
        statcache_counts(&answered, &kept);
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "stats_answered_from_memory: %llu\nstat_answers_kept: %llu\nopens_from_memory: %llu\n", (unsigned long long)answered,
                                      (unsigned long long)kept, (unsigned long long)syscall_opens_from_memory());
    }
    {
        uint64_t why[10];
        uspace_declined_faults(why);
        at += (uint32_t)kfmt_snprintf(out + at, room - at,
                                      "file_pages_without_the_kernel_lock: %llu\nfaults_declined: no_region %llu file %llu shared %llu executable %llu rights_or_huge %llu megapage %llu "
                                      "already_mapped %llu no_frame %llu shared_table %llu other %llu\n",
                                      (unsigned long long)uspace_file_pages_without_the_lock(), (unsigned long long)why[0], (unsigned long long)why[1],
                                      (unsigned long long)why[2], (unsigned long long)why[3],
                                      (unsigned long long)why[4], (unsigned long long)why[5], (unsigned long long)why[6], (unsigned long long)why[7],
                                      (unsigned long long)why[8], (unsigned long long)why[9]);
    }
    {
        uint64_t hk[3];
        timer_housekeeping_looks(hk);
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "housekeeping: looks %llu cycles_each %llu of_them_asking_when %llu\n", (unsigned long long)hk[0],
                                      (unsigned long long)(hk[0] != 0u ? hk[1] / hk[0] : 0u), (unsigned long long)(hk[0] != 0u ? hk[2] / hk[0] : 0u));
    }
    {
        uint64_t every[2][16];
        trap_every_entry(every);
        at += (uint32_t)kfmt_snprintf(out + at, room - at,
                                      "entries: calls %llu page_faults %llu %llu %llu illegal %llu timer %llu software %llu external %llu\n",
                                      (unsigned long long)every[0][8], (unsigned long long)every[0][12], (unsigned long long)every[0][13],
                                      (unsigned long long)every[0][15], (unsigned long long)every[0][2], (unsigned long long)every[1][5],
                                      (unsigned long long)every[1][1], (unsigned long long)every[1][9]);
    }
    return at;
}

static int32_t trapcost_write(const char *text, uint32_t n) {
    uint64_t call = 0;
    for (uint32_t i = 0; i < n && text[i] >= '0' && text[i] <= '9'; i++) {
        call = call * 10u + (uint64_t)(text[i] - '0');
    }
    trap_cost(n != 0u && text[0] >= '0' && text[0] <= '9', call);
    return (int32_t)n;
}

/* `/proc/hwcrypto`: whether the engine is there and right, and what it has done. */
static uint32_t hwcrypto_file(char *out, uint32_t room) {
    uint64_t by_engine = 0, by_processor = 0;
    hwhash_counts(&by_engine, &by_processor);
    return (uint32_t)kfmt_snprintf(out, room,
                                   "present: %s\nanswers_right: %s\nfile_hashes_by_the_engine: %llu\nfile_hashes_by_the_processor: %llu\n"
                                   "hashes: %llu\naes_blocks: %llu\ntimeouts: %llu\nfound_taken: %llu\n",
                                   soc_crypto.regs != NULL ? "yes" : "no", crypto_answers_right ? "yes" : "no",
                                   (unsigned long long)by_engine, (unsigned long long)by_processor,
                                   (unsigned long long)soc_crypto.hashes, (unsigned long long)soc_crypto.aes_blocks,
                                   (unsigned long long)soc_crypto.timeouts, (unsigned long long)soc_crypto.found_taken);
}

/* What the small things every trap and every call does cost here, in cycles each, measured in place: read it
 * and the kernel runs each 20,000 times (`/proc/primcost`, the file-operations work of 2027-01-01). */
#define PRIMCOST_ROUNDS 20000u

static uint64_t primcost_cycles(void) {
    uint64_t c;
    __asm__ volatile("rdcycle %0" : "=r"(c));
    return c;
}

static uint64_t primcost_word;

#define PRIMCOST(text, statement)                                                                                 \
    do {                                                                                                          \
        uint64_t from = primcost_cycles();                                                                        \
        for (uint32_t i = 0; i < PRIMCOST_ROUNDS; i++) {                                                          \
            statement;                                                                                            \
        }                                                                                                         \
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "%s %llu\n", text,                                     \
                                      (unsigned long long)((primcost_cycles() - from) / PRIMCOST_ROUNDS));        \
    } while (0)

static uint32_t primcost_file(char *out, uint32_t room) {
    uint32_t at = 0;
    volatile uint64_t sink = 0;
    PRIMCOST("empty_loop", sink = i);
    PRIMCOST("rdcycle", sink = primcost_cycles());
    PRIMCOST("timer_ns", sink = timer_ns());
    PRIMCOST("smp_hart_index", sink = smp_hart_index());
    PRIMCOST("uspace_current", sink = (uint64_t)(uintptr_t)uspace_current());
    PRIMCOST("atomic_add", (void)__atomic_add_fetch(&primcost_word, 1u, __ATOMIC_RELAXED));
    PRIMCOST("klock_tag", klock_tag(5u));
    PRIMCOST("klock_held", sink = klock_held());
    PRIMCOST("sched_leave_if_ended", sched_leave_if_ended());
    PRIMCOST("sched_signal_pending", sink = sched_signal_pending());
    PRIMCOST("sched_current_is_ended", sink = sched_current_is_ended());
    PRIMCOST("vdso_note_time", vdso_note_time(0));
    PRIMCOST("uspace_charge_user_time", uspace_charge_user_time(0));
    PRIMCOST("fd_done", fd_done());
    PRIMCOST("sched_arm_timer", sched_arm_timer());
    PRIMCOST("kzalloc_4k_and_kfree", kfree(kzalloc(4096u)));
    PRIMCOST("kzalloc_64_and_kfree", kfree(kzalloc(64u)));
    {
        phys_t frame = 0;
        PRIMCOST("zeroed_user_page_and_back", (void)(mem_alloc_zeroed_user_page(&frame) == KERR_OK && mem_free_pages(frame, 1) == KERR_OK));
        PRIMCOST("page_frame_and_back", (void)(mem_alloc_pages(1, 1, &frame) == KERR_OK && mem_free_pages(frame, 1) == KERR_OK));
    }
    {
        uint64_t x[4];
        xfsmount_primcosts(x);
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "cache_block_taken_and_let_go %llu\ninode_read %llu\ngroup_header_fetched %llu\npath_looked_up %llu\n",
                                      (unsigned long long)x[0], (unsigned long long)x[1], (unsigned long long)x[2], (unsigned long long)x[3]);
    }
    {
        static uint8_t pages[16u * 4096u], page[4096u];
        PRIMCOST("memcpy_4k_in_the_first_cache", (pages[i % 4096u] = (uint8_t)i, (void)__builtin_memcpy(page, pages, 4096u), sink += page[i % 4096u]));
        PRIMCOST("memcpy_4k_of_16_pages_in_turn",
                 (pages[i] = (uint8_t)i, (void)__builtin_memcpy(page, pages + (i % 16u) * 4096u, 4096u), sink += page[i % 4096u]));
        PRIMCOST("memset_4k", ((void)__builtin_memset(page, (int)i, 4096u), sink += page[i % 4096u]));
        PRIMCOST("user_copy_4k_of_16_pages_in_turn",
                 (pages[i] = (uint8_t)i, uspace_copy_out_ready((virt_t)(uintptr_t)page, pages + (i % 16u) * 4096u, 4096u), sink += page[i % 4096u]));
        PRIMCOST("user_copy_4k_not_aligned_alike",
                 (pages[i] = (uint8_t)i, uspace_copy_out_ready((virt_t)(uintptr_t)page, pages + (i % 15u) * 4096u + 3u, 4096u), sink += page[i % 4096u]));
    }
    (void)sink;
    return at;
}

/* `/proc/hwcryptobench`: 1 MiB through the engine and through the processor, in microseconds. */
static uint32_t hwcryptobench_file(char *out, uint32_t room) {
    uint8_t digest[SHA256_DIGEST], key[16] = {1, 2, 3};
    uint64_t t0, hash_hw, hash_sw, aes_hw;
    if (!crypto_answers_right || !crypto_jh7110_take(&soc_crypto)) {
        return (uint32_t)kfmt_snprintf(out, room, "engine: not to be had\n");
    }
    t0 = timer_ns();
    for (uint32_t i = 0; i < 16u; i++) {
        (void)crypto_jh7110_hash(&soc_crypto, CRYPTO_HASH_SHA256, crypto_trial, sizeof crypto_trial, digest, 8);
    }
    hash_hw = timer_ns() - t0;
    t0 = timer_ns();
    for (uint32_t i = 0; i < 16u; i++) {
        sha256(crypto_trial, sizeof crypto_trial, digest);
    }
    hash_sw = timer_ns() - t0;
    t0 = timer_ns();
    (void)crypto_jh7110_aes_begin(&soc_crypto, key, sizeof key, CRYPTO_AES_ECB, false, NULL);
    for (uint32_t i = 0; i < 16u; i++) {
        (void)crypto_jh7110_aes_blocks(&soc_crypto, crypto_trial, crypto_trial, sizeof crypto_trial / CRYPTO_AES_BLOCK);
    }
    crypto_jh7110_aes_end(&soc_crypto);
    aes_hw = timer_ns() - t0;
    crypto_jh7110_give(&soc_crypto);
    return (uint32_t)kfmt_snprintf(out, room, "sha256_engine_us_per_mib: %llu\nsha256_processor_us_per_mib: %llu\naes128_engine_us_per_mib: %llu\n",
                                   (unsigned long long)(hash_hw / 1000u), (unsigned long long)(hash_sw / 1000u),
                                   (unsigned long long)(aes_hw / 1000u));
}

static void start_the_crypto_engine(const struct fdt *fdt) {
    int rc = crypto_jh7110_init(&soc_crypto, fdt);
    bool abc, block, aes;
    (void)procfs_add("/proc/kcost", kcost_file);
    (void)procfs_add("/proc/primcost", primcost_file);
    (void)procfs_add_writer("/proc/kcost", kcost_write);
    (void)procfs_add("/proc/kprof", kprof_file);
    (void)procfs_add_writer("/proc/kprof", kprof_write);
    (void)procfs_add("/proc/trapcost", trapcost_file);
    (void)procfs_add_writer("/proc/trapcost", trapcost_write);
    (void)procfs_add("/proc/pcsamples", pcsample_file);
    (void)procfs_add_writer("/proc/pcsamples", pcsample_write);
    trap_set_sampler(pcsample_take);
    (void)procfs_add("/proc/hwcrypto", hwcrypto_file);
    (void)procfs_add("/proc/hwcryptobench", hwcryptobench_file);
    if (rc != KERR_OK) {
        kprintf("crypto: no crypto engine (rc %d)\n", rc);
        return;
    }
    for (uint32_t i = 0; i < sizeof crypto_trial; i++) {
        crypto_trial[i] = (uint8_t)(i * 31u + 7u);
    }
    abc = the_engine_hashes_as_the_processors_do("abc", 3);
    block = the_engine_hashes_as_the_processors_do(crypto_trial, 64) && the_engine_hashes_as_the_processors_do(crypto_trial, sizeof crypto_trial);
    aes = the_engine_encrypts_the_published_block();
    crypto_answers_right = abc && block && aes;
    if (crypto_answers_right && !cmdline_has(boot_cmdline, "minikern.nohwcrypto")) {
        hwhash_use(&soc_crypto); /* the long hashes go to it from here (kernel/hwhash.h) */
        checksum_a_file();       /* minikern.sha's file once more, now by the engine: the two times side by side */
    }
    kprintf("crypto: the chip's engine: sha256 of three bytes %s, of whole blocks %s, aes %s\n", abc ? "right" : "WRONG",
            block ? "right" : "WRONG", aes ? "right" : "WRONG");
}

static void sample_thermal_from_beat(void) {
    temp_jh7110_sample(&soc_temp);
}

/* The sensor as the governor reads it: an unreadable sensor is said as
 * such, and the governor takes that as the critical temperature. */
static int32_t die_temp_for_the_governor(void) {
    int32_t mdeg = temp_jh7110_millidegrees(&soc_temp);
    return mdeg == TEMP_UNREADABLE ? GOVERNOR_NO_READING : mdeg;
}

/* `minikern.governor=thermal|ondemand|off` (thermal when absent) and
 * `minikern.governor.throttle=<mC>`, which moves the throttle point — a
 * board at room temperature proves throttling only with one below it. */
static void start_the_governor(const struct fdt *fdt) {
    struct cpufreq_policy policy;
    enum governor_mode mode = GOVERNOR_THERMAL;
    if (cmdline_equals(boot_cmdline, "minikern.governor", "off")) {
        kprintf("governor: off (minikern.governor=off)\n");
        return;
    }
    if (cmdline_equals(boot_cmdline, "minikern.governor", "ondemand")) {
        mode = GOVERNOR_ONDEMAND;
    }
    if (cpufreq_jh7110_init(fdt, &policy) == 0) {
        kprintf("governor: not started: no operating points to choose from\n");
        return;
    }
    policy.throttle_mC = (int32_t)cmdline_number(boot_cmdline, "minikern.governor.throttle",
                                                 (uint64_t)policy.throttle_mC);
    if (govern_start(&policy, mode, die_temp_for_the_governor, cpufreq_jh7110_set_khz) != KERR_OK) {
        kprintf("governor: not started: the policy or the beat refused it\n");
    }
}

/* `/proc`, `/sys` and `/dev`, on every machine. It was the tail of the
 * temperature sensor's bring-up, so a board whose sensor did not bind (and
 * the emulator, which has none) ran its programs with no /proc at all. */
/* `/proc/klockphases`: "tag entered us", the time inside holds by the tag
 * the holder was in; the tags with a quarter of a percent of it or more. */
static uint32_t klock_phases_file(char *out, uint32_t room) {
    struct klock_phase ph;
    uint32_t at = 0, khz = cpufreq_jh7110_current_khz();
    uint64_t all = 0;
    for (uint32_t i = 0; klock_phase(i, &ph); i++) {
        all += ph.cycles;
    }
    for (uint32_t i = 0; klock_phase(i, &ph) && at < room; i++) {
        size_t n;
        if (ph.cycles < all / 400u) {
            continue; /* a file holds a page: only what is a quarter of a percent or more */
        }
        n = kfmt_snprintf(out + at, room - at, "%llx %llu %llu\n", (unsigned long long)ph.tag,
                                 (unsigned long long)ph.count,
                                 (unsigned long long)(khz != 0u ? ph.cycles * 1000u / khz : 0u));
        at += n < room - at ? (uint32_t)n : room - at;
    }
    return at;
}

/* `/proc/blockcache`: the root disk's block cache (core/bcache.h) and the
 * names kept above it (xfsmount.c). */
static uint32_t blockcache_file(char *out, uint32_t room) {
    struct bcache_counts n = {0};
    if (disk_cache() != NULL) {
        bcache_counts(disk_cache(), &n);
    }
    uint64_t names_found = 0, names_searched = 0;
    xfsmount_name_counts(&names_found, &names_searched);
    return (uint32_t)kfmt_snprintf(out, room,
                                   "blocks: %u\nheld: %u\ndirty: %u\nfound_in_memory: %llu\nread_from_disk: %llu\n"
                                   "written: %llu\nnames_from_memory: %llu\nnames_searched: %llu\n",
                                   n.slots, n.valid, n.dirty, (unsigned long long)n.hits,
                                   (unsigned long long)n.misses, (unsigned long long)n.writebacks,
                                   (unsigned long long)names_found, (unsigned long long)names_searched);
}

/* `/proc/sysarea`: the system-information area's pictures. */
static uint32_t sysarea_file(char *out, uint32_t room) {
    return (uint32_t)kfmt_snprintf(out, room, "system_info_pictures: %llu\n",
                                   (unsigned long long)sysarea_pictures());
}

/* Memory is wanted: the file cache's idle files first, then the page
 * cache's clean pages. */
static uint32_t shrink_the_caches(uint32_t pages) {
    uint32_t freed = filecache_shrink(pages);
    return freed >= pages ? freed : freed + filepages_shrink(pages - freed);
}

/* `/proc/klocksites`: "caller tag holds held_us max_us", one line a site (a
 * caller is an address: `nm` of the image's ELF twin names it). */
static uint32_t klock_sites_file(char *out, uint32_t room) {
    struct klock_site s;
    uint32_t at = 0, khz = cpufreq_jh7110_current_khz();
    for (uint32_t i = 0; klock_site(i, &s) && at < room; i++) {
        size_t n = kfmt_snprintf(out + at, room - at, "%llx %llx %llu %llu %llu\n", (unsigned long long)s.caller,
                                 (unsigned long long)s.tag, (unsigned long long)s.count,
                                 (unsigned long long)(khz != 0u ? s.cycles * 1000u / khz : 0u),
                                 (unsigned long long)(khz != 0u ? s.max_cycles * 1000u / khz : 0u));
        at += n < room - at ? (uint32_t)n : room - at;
    }
    return at;
}

/* `/proc/klocklong`: the last holds over 5 ms, "caller syscall us: tag@us…",
 * each tag with the microseconds into the hold it was set at. */
static uint32_t klock_long_file(char *out, uint32_t room) {
    struct klock_long l;
    uint32_t at = 0, khz = cpufreq_jh7110_current_khz();
    for (uint32_t i = 0; klock_long_hold(i, &l) && at < room; i++) {
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "%llx %lld %llu:", (unsigned long long)l.caller,
                                      (long long)l.syscall,
                                      (unsigned long long)(khz != 0u ? l.cycles * 1000u / khz : 0u));
        for (uint64_t t = 0; t < l.tags && at < room; t++) {
            at += (uint32_t)kfmt_snprintf(out + at, room - at, " %llx@%llu", (unsigned long long)l.tag[t],
                                          (unsigned long long)(khz != 0u ? l.at[t] * 1000u / khz : 0u));
        }
        at += at < room ? (uint32_t)kfmt_snprintf(out + at, room - at, "\n") : 0u;
    }
    return at;
}

/* `/proc/futexes`: how futex calls ended. */
static uint32_t futexes_file(char *out, uint32_t room) {
    struct futex_counts c;
    sys_thread_futex_counts(&c);
    return (uint32_t)kfmt_snprintf(out, room,
                                   "waits: %llu\nwaits_not_needed: %llu\nwakes: %llu\nwakes_of_nobody: %llu\n"
                                   "wakes_without_the_lock: %llu\nwaits_without_the_lock: %llu\n",
                                   (unsigned long long)c.waits, (unsigned long long)c.waits_not_needed,
                                   (unsigned long long)c.wakes, (unsigned long long)c.wakes_of_nobody,
                                   (unsigned long long)fastcall_futex_wakes(),
                                   (unsigned long long)fastcall_futex_waits());
}

/* `/proc/beats`: each housekeeping hook, "address runs total_us worst_us".
 * They run in the timer interrupt with the kernel lock: one that takes
 * milliseconds is milliseconds in which nothing else enters the kernel. */
static uint32_t beats_file(char *out, uint32_t room) {
    struct timer_hook_cost c;
    uint32_t at = 0;
    for (uint32_t i = 0; i < 16u && at < room; i++) {
        if (timer_housekeeping_cost(i, &c)) {
            at += (uint32_t)kfmt_snprintf(out + at, room - at, "%llx %llu %llu %llu\n", (unsigned long long)c.hook,
                                          (unsigned long long)c.runs, (unsigned long long)(c.total_ns / 1000u),
                                          (unsigned long long)(c.worst_ns / 1000u));
        }
    }
    return at;
}

/* `/proc/faults`: what the page faults are and what each kind costs (plan
 * K4.3: which of them a lock for each address space would take out of the
 * kernel lock first). */
static uint32_t faults_file(char *out, uint32_t room) {
    static const char *const names[USPACE_FAULT_KINDS] = {"copy_on_write", "from_swap", "fresh_page", "file_page", "stale"};
    uint32_t n = 0;
    for (uint32_t k = 0; k < USPACE_FAULT_KINDS && n < room; k++) {
        struct uspace_fault_time t = uspace_fault_time((enum uspace_fault_kind)k);
        n += (uint32_t)kfmt_snprintf(out + n, room - n, "%s: %llu faults, %llu ms in all, %llu us each, worst %llu us\n", names[k],
                                 (unsigned long long)t.count, (unsigned long long)(t.ns / 1000000u),
                                 (unsigned long long)(t.count != 0 ? t.ns / t.count / 1000u : 0u), (unsigned long long)(t.worst_ns / 1000u));
    }
    return n < room ? n : room;
}

/* `/proc/misaligned`: the loads and stores the firmware did in each hart's
 * place because they were not aligned (arch/riscv/sbifw.h), as each hart
 * last noted them, and their sum. A program that makes them runs at a
 * crawl there and nothing else says so. */
static uint32_t misaligned_file(char *out, uint32_t room) {
    struct sbifw_counts c;
    struct sbifw_firmware f;
    uint64_t loads = 0, stores = 0;
    uint32_t at = 0;
    sbifw_firmware(&f);
    sbifw_note(); /* the hart that reads is up to date at least */
    at += (uint32_t)kfmt_snprintf(out, room, "firmware: sbi %ld.%ld implementer %ld version 0x%lx pmu %ld\n", f.spec >> 24,
                                  f.spec & 0xffffff, f.implementer, f.version, f.has_pmu);
    for (uint32_t i = 0; i < smp_hart_count() && at < room; i++) {
        sbifw_counts_of(i, &c);
        loads += c.loads, stores += c.stores;
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "hart %u: loads %llu stores %llu state %u notes %llu error %ld\n", i,
                                      (unsigned long long)c.loads, (unsigned long long)c.stores, c.state,
                                      (unsigned long long)c.notes, c.refusal);
    }
    at += at < room ? (uint32_t)kfmt_snprintf(out + at, room - at, "loads: %llu\nstores: %llu\n",
                                              (unsigned long long)loads, (unsigned long long)stores) : 0u;
    return at;
}

/* `/proc/callerrors`: whether every failing system call is printed on the
 * console (`minikern.errors` at boot), and root's switch for it while the
 * system runs: `echo 1 >` before the program under suspicion is started,
 * `echo 0 >` after; `echo 2 >` leaves out the failures every working
 * program gets (EAGAIN, ETIMEDOUT, EINTR, musl's stack probe). A port of a large program is found out this way, one
 * refused call at a time, without a boot for each look. */
static uint32_t call_errors_file(char *out, uint32_t room) {
    return (uint32_t)kfmt_snprintf(out, room, "%u\n", syscall_tracing_errors() ? 1u : 0u);
}

static int32_t call_errors_switch(const char *text, uint32_t n) {
    if (uspace_euid() != 0u) {
        return KERR_ACCES;
    }
    if (n == 0u || text[0] < '0' || text[0] > '2') {
        return KERR_INVAL;
    }
    if (text[0] == '2') {
        syscall_trace_errors_briefly();
    } else {
        syscall_trace_errors(text[0] == '1');
    }
    return (int32_t)n;
}

/* `echo 0 > /proc/klocksites` (root): the count starts again; `echo 1`
 * starts counting on a boot that did not (a search on every release from then on). */
static int32_t klock_sites_reset(const char *text, uint32_t n) {
    if (uspace_euid() != 0u) {
        return KERR_ACCES;
    }
    if (n == 0u || (text[0] != '0' && text[0] != '1')) {
        return KERR_INVAL;
    }
    if (text[0] == '1') {
        klock_count_sites(true); /* a boot without minikern.klocksites can still be asked */
    }
    klock_forget_sites();
    return (int32_t)n;
}

/* `echo 0 > /proc/slowopens` (root): the record starts again. */
static int32_t slowopens_reset(const char *text, uint32_t n) {
    if (uspace_euid() != 0u) {
        return KERR_ACCES;
    }
    if (n == 0u || text[0] != '0') {
        return KERR_INVAL;
    }
    slowopen_forget();
    return (int32_t)n;
}

static void bring_up_proc(void) {
    (void)procfs_add("/proc/klock", klock_file);
    (void)procfs_add("/proc/filecache", filecache_report);
    (void)procfs_add("/proc/sysarea", sysarea_file);
    (void)procfs_add("/proc/blockcache", blockcache_file);
    (void)procfs_add("/proc/filepages", filepages_report);
    (void)procfs_add("/proc/klockphases", klock_phases_file);
    (void)procfs_add("/proc/syscalls", syscall_times_file);
    (void)procfs_add_writer("/proc/syscalls", syscall_times_write);
    (void)procfs_add("/proc/spacecalls", syscall_space_file);
    (void)procfs_add("/proc/slowopens", slowopen_file);
    (void)procfs_add_writer("/proc/slowopens", slowopens_reset);
    (void)procfs_add("/proc/klocksites", klock_sites_file);
    (void)procfs_add_writer("/proc/klocksites", klock_sites_reset);
    (void)procfs_add("/proc/callerrors", call_errors_file);
    (void)procfs_add_writer("/proc/callerrors", call_errors_switch);
    (void)procfs_add("/proc/klocklong", klock_long_file);
    (void)procfs_add("/proc/beats", beats_file);
    (void)procfs_add("/proc/misaligned", misaligned_file);
    (void)procfs_add("/proc/faults", faults_file);
    (void)procfs_add("/proc/schedlock", sched_lock_report);
    (void)procfs_add("/proc/futexes", futexes_file);
    klock_count_sites(cmdline_has(boot_cmdline, "minikern.klocksites"));
    (void)procfs_add("/proc/sleeps", sleeps_file);
    procfiles_install();
    /* `minikern.cpuwhy`: where the processors' time goes, every 10 s. */
    if (cmdline_has(boot_cmdline, "minikern.cpuwhy")) {
        (void)syscall_times_write("1", 1u); /* it prints the calls' times */
        cpuwhy_install(cpufreq_jh7110_current_khz);
    }
}

/* ── /proc/sensors: every temperature sensor the board has ─────────────── */

static struct sensorlist sensors;
static uint64_t drive_asked_ns; /* when the drive was last asked; 0: never */
static bool drive_being_asked;

#define DRIVE_ASK_EVERY_NS 5000000000ull /* the drive's health log is one of its commands: asked seldom */

/* The drive's temperatures taken into the list, at most once in five seconds
 * and by one reader at a time: the command's wait lets the kernel lock go,
 * and a second reader then takes the readings there are. */
static void ask_the_drive(void) {
    static const char *const names[NVME_TEMPERATURES] = {"nvme0",   "nvme0.1", "nvme0.2", "nvme0.3", "nvme0.4",
                                                         "nvme0.5", "nvme0.6", "nvme0.7", "nvme0.8"};
    int32_t mdeg[NVME_TEMPERATURES];
    char what[SENSORLIST_WHAT];
    if (drive_being_asked || (drive_asked_ns != 0 && timer_ns() - drive_asked_ns < DRIVE_ASK_EVERY_NS)) {
        return;
    }
    drive_being_asked = true;
    if (nvme_temperatures(mdeg) != 0) {
        for (uint32_t i = 0; i < NVME_TEMPERATURES; i++) {
            if (i == 0) {
                (void)kfmt_snprintf(what, sizeof what, "NVMe drive, composite (%s)", nvme_model());
            } else {
                (void)kfmt_snprintf(what, sizeof what, "NVMe drive, sensor %u", i);
            }
            if (mdeg[i] != INT32_MIN) {
                sensorlist_take(&sensors, names[i], what, mdeg[i]);
            }
        }
    }
    drive_asked_ns = timer_ns();
    drive_being_asked = false;
}

/* `/proc/sensors`: a line a sensor, "<name> <now> <lowest> <highest> <what
 * it is>", in millidegrees Celsius (core/sensorlist.h). The SoC's own sensor
 * and, when the disk is an NVMe drive, its composite temperature and the
 * sensors it reports. `/proc/thermal` stays the SoC's alone. */
static uint32_t sensors_file(char *out, uint32_t room) {
    int32_t now = temp_jh7110_millidegrees(&soc_temp), lowest = 0, highest = 0;
    uint64_t readings = 0;
    temp_jh7110_extremes(&soc_temp, &lowest, &highest, &readings);
    if (now != TEMP_UNREADABLE && readings != 0) {
        sensorlist_set(&sensors, "soc", "SoC die (starfive,jh7110-temp)", now, lowest, highest);
    }
    if (disk_kind()[0] == 'n') {
        ask_the_drive();
    }
    return sensorlist_text(&sensors, out, room);
}

static void bring_up_thermal(uint64_t dtb) {
    struct fdt fdt;
    if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
        return;
    }
    if (temp_jh7110_init(&soc_temp, &fdt, "/soc/temperature-sensor@120e0000") != KERR_OK) {
        kprintf("temp: /soc/temperature-sensor@120e0000 did not bind\n");
        return;
    }
    /* **Registered before anything can open it**, which is this file's own
     * rule: a port installed late is a port that was not installed, and that
     * has cost this tree two bugs. */
    (void)procfs_add("/proc/thermal", thermal_file);
    (void)procfs_add("/proc/sensors", sensors_file);
    procfiles_set_thermometer(read_the_thermometer);
    (void)procfs_add("/proc/net/dwmac", dwmac_file);
    /* **Sampling starts with the sensor**, not with the terminal it was
     * first attached to: the range is only the boot's range if it begins
     * where the readings begin. */
    /* Each on its own interval: a beat for one every 10 ms was what kept an
     * idle machine taking 100 interrupts a second (ROADMAP §5). */
    (void)timer_add_housekeeping_every(sample_thermal_from_beat, 100000000ull);
    start_the_random_number_block(&fdt);
    start_the_crypto_engine(&fdt);
    timer_answer_from_the_cycles(!cmdline_has(boot_cmdline, "minikern.slowclock"));
    statcache_enable(!cmdline_has(boot_cmdline, "minikern.nostatcache"));
    syscall_keep_opens(!cmdline_has(boot_cmdline, "minikern.noopenskept"));
    xfs_log_whole_blocks(cmdline_has(boot_cmdline, "minikern.logwhole"));
    xfs_log_each_operation(cmdline_has(boot_cmdline, "minikern.logeach"));
    uspace_file_faults_without_the_lock(!cmdline_has(boot_cmdline, "minikern.nofilefaults"));
    sched_idle_retakes_the_lock(cmdline_has(boot_cmdline, "minikern.idleretake"));
    mmu_fence_the_whole_for_a_page(cmdline_has(boot_cmdline, "minikern.tlbwhole"));
    sched_poke_every_idle_hart(!cmdline_has(boot_cmdline, "minikern.pokeone")); /* one hart told: no gain shown yet, so asked for */
    (void)timer_add_housekeeping_every(watch_for_borrowed_writes_from_beat, 1000000000ull);
    start_the_governor(&fdt);
    {
        int32_t mdeg = temp_jh7110_millidegrees(&soc_temp);
        if (mdeg == TEMP_UNREADABLE) {
            kprintf("temp: the sensor is bound but its reading is out of range (raw %u)\n",
                    temp_jh7110_raw(&soc_temp));
            temp_jh7110_dump(&soc_temp);
            return;
        }
        /* **A plausibility verdict, not just a number**, so that a board
         * case can assert something a broken sensor would fail. The range
         * is deliberately wide — the operator has a radiator and a fan, but
         * a hot day in a case is a different number — and what it excludes
         * is the failure modes this driver actually had: a raw zero reading
         * as -81 C, and a wrong register offset reading as something
         * absurd. A test that asserted a temperature would fail on a cold
         * morning; one that asserts "plausible" fails only when it should. */
        bool plausible = mdeg > 10000 && mdeg < 90000;
        kprintf("temp: the die is at %d millidegrees (raw %u), which is %s; /proc/thermal "
                "reports it\n",
                mdeg, temp_jh7110_raw(&soc_temp),
                plausible ? "a plausible die temperature" : "**not a plausible temperature**");
    }
}

static void bring_up_the_buses(uint64_t dtb) {
    struct fdt fdt;
    if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
        return;
    }
    prove_the_spi(&fdt);
    prove_the_i2c(&fdt);
    prove_the_pwm(&fdt);
    prove_the_watchdog(&fdt);
    /* **And the one that is not there.** The roadmap asks for an RTC; this
     * board's tree names none, and `minikern.buses` is the evidence — every
     * spelling tried, nothing found. The VisionFive 2 has no battery-backed
     * clock fitted, so there is no device to drive rather than a driver
     * missing. Said out loud, because "no RTC driver" and "no RTC" are
     * different facts and only one of them is work. */
    kprintf("rtc: the tree names no real-time clock on this board\n");
}

/* `minikern.mac=<aa:bb:cc:dd:ee:ff>`: the Ethernet's hardware address, in
 * place of the one the firmware gave. For a network on which another device
 * already answers to the board's own. A value that is not a station address
 * is said and ignored. */
static void use_the_hardware_address_asked_for(void) {
    size_t len = 0;
    const char *v = cmdline_value(boot_cmdline, "minikern.mac", &len);
    uint8_t mac[ETH_ALEN];
    if (v == NULL) {
        return;
    }
    if (mac_parse(v, (uint32_t)len, mac) != KERR_OK) {
        kprintf("net: \"minikern.mac=\" wants six hex pairs with colons, a station's; ignored\n");
        return;
    }
    dwmac_use_address(mac);
}

/* An IPv4 address from the option `key`, or 0 when it is absent or malformed. */
static ip4_t address_option(const char *key) {
    size_t len = 0;
    const char *v = cmdline_value(boot_cmdline, key, &len);
    ip4_t ip = 0;
    return v != NULL && ip4_parse(v, (uint32_t)len, &ip) == KERR_OK ? ip : 0;
}

/* `minikern.ip=<a.b.c.d/n>`, with `minikern.gw=` and `minikern.dns=` beside
 * it: a fixed address and no DHCP. False when the option is absent or
 * malformed (said), and DHCP is then asked as before. */
static bool start_with_a_fixed_address(void) {
    size_t len = 0;
    const char *v = cmdline_value(boot_cmdline, "minikern.ip", &len);
    ip4_t ip = 0;
    uint32_t prefix = 0;
    if (v == NULL) {
        return false;
    }
    if (ip4_parse_with_prefix(v, (uint32_t)len, &ip, &prefix) != KERR_OK) {
        kprintf("net: \"minikern.ip=\" wants a.b.c.d/n; asking DHCP instead\n");
        return false;
    }
    knet_start_static(ip, prefix, address_option("minikern.gw"), address_option("minikern.dns"));
    kprintf("net: a fixed address (minikern.ip), DHCP not asked\n");
    return true;
}

/* ── the second Ethernet port (plan K11.1) ───────────────────────────── */

#define SECOND_PORT_LOOK_NS 1000000000ull

static struct fdt second_port_tree; /* the device tree, for a link that comes later */

static void on_second_gmac_interrupt(void *self) {
    (void)self;
    (void)dwmac_second_handle_interrupt();
}

/* One wired port as the ethwatch thread follows it. A link seen gone is
 * believed at the second look: one bad read must not move the computer's
 * address to another interface and back. */
struct watched_port {
    const char *name;
    bool (*carrier)(const struct fdt *fdt, uint32_t *mbit, bool *full_duplex);
    void (*cable)(bool in);
    bool watched, was_in;
    uint32_t misses;
};

static struct watched_port watched_ports[2] = {
    {.name = "eth0", .carrier = dwmac_carrier, .cable = knet_first_cable, .was_in = true},
    {.name = "eth1", .carrier = dwmac_second_carrier, .cable = knet_second_cable},
};

static void look_at_the_port(struct watched_port *p) {
    uint32_t mbit = 0;
    bool full = false, in = p->carrier(&second_port_tree, &mbit, &full);
    p->misses = in ? 0u : p->misses + 1u;
    if (in == p->was_in || (!in && p->misses < 2u)) {
        return;
    }
    p->was_in = in;
    if (in) {
        kprintf("net: %s has a cable: %u Mbit %s duplex\n", p->name, mbit, full ? "full" : "half");
    } else {
        kprintf("net: %s's cable is out\n", p->name);
    }
    p->cable(in);
}

/* The ethwatch thread: a look at each wired port's link every second, and
 * the network told when a cable came or went. Ends never. */
static void watch_the_wired_ports(void *arg) {
    (void)arg;
    for (;;) {
        (void)sched_sleep_until(timer_ns() + SECOND_PORT_LOOK_NS);
        for (uint32_t i = 0; i < 2u; i++) {
            if (watched_ports[i].watched) {
                look_at_the_port(&watched_ports[i]);
            }
        }
    }
}

/* The second port's receive interrupt, as the first's has its own. Without
 * one the beat's poll is what reads it (`poll_net_from_tick`). */
static void arm_the_second_ports_interrupt(void) {
    static const struct irq_handler gmac = {.handle = on_second_gmac_interrupt, .name = "gmac0_irq"};
    uint32_t source = dwmac_second_irq();
    if (source != 0 && irq_register(source, &gmac) == KERR_OK) {
        dwmac_second_enable_rx_interrupt();
        kprintf("net: eth1 receive interrupt %u armed\n", source);
        return;
    }
    kprintf("net: no interrupt for eth1 (source %u): it is read on the beat\n", source);
    (void)timer_add_housekeeping_hook(poll_net_from_tick);
}

/* The controller the boot did not take, as the interface eth1: started
 * with or without a cable. `minikern.oneport` leaves it alone (the control:
 * no second port). */
static void open_the_second_port(void) {
    static struct frame_sink sink;
    const struct netdev_port *port = NULL;
    uint8_t mac[ETH_ALEN];
    int rc = dwmac_second_open(&second_port_tree, &port);
    if (rc != KERR_OK) {
        kprintf("net: the second Ethernet port is not in use (rc %d)\n", rc);
        return;
    }
    dwmac_second_address(mac);
    sink = knet_add_second(mac, port);
    dwmac_second_set_sink(&sink);
    arm_the_second_ports_interrupt();
    watched_ports[1].watched = true;
    kprintf("net: eth1 is the second Ethernet port, %02x:%02x:%02x:%02x:%02x:%02x, waiting for a cable\n", mac[0],
            mac[1], mac[2], mac[3], mac[4], mac[5]);
}

/* Both wired ports followed for cables that come and go, the second one
 * opened first. Nothing on a machine whose network is not the board's own
 * Ethernet. */
static void bring_up_the_second_port(uint64_t dtb) {
    if (!net_over_gmac || fdt_open(&second_port_tree, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
        return;
    }
    watched_ports[0].watched = true;
    if (!cmdline_has(boot_cmdline, "minikern.oneport")) {
        open_the_second_port();
    }
    if (sched_start_kernel_thread("ethwatch", watch_the_wired_ports, NULL, 0u) != KERR_OK) {
        kprintf("net: no thread to watch the wired ports: a cable that comes or goes is not seen\n");
    }
}

static void bring_up_network(uint64_t dtb) {
    static bool up;
    if (up) {
        return; /* a netboot brought it up before storage */
    }
    up = true;
    struct fdt fdt;
    const struct netdev_port *port = NULL;
    uint8_t mac[ETH_ALEN];
    uint32_t xid = 0;
    int rc;
    if (cmdline_has(boot_cmdline, "minikern.net=off")) {
        kprintf("net: left down (minikern.net=off)\n");
        return;
    }
    if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
        return;
    }
    /* **virtio first, then the board's own Ethernet.** virtio is what the
     * emulator offers and the tests run against; the GMAC is what the
     * board has. Trying virtio first keeps every existing case behaving
     * identically, and a board with no virtio falls through to real
     * hardware instead of reporting that it has no network — which is what
     * it did, with the driver sitting right there working. */
    rc = virtio_net_init(&fdt, &port, mac);
    if (rc != KERR_OK) {
        /* Before probing: the filter is written while the address is taken. */
        dwmac_use_strict_filter(!cmdline_has(boot_cmdline, "minikern.netpromisc"));
        use_the_hardware_address_asked_for();
        rc = cmdline_has(boot_cmdline, "minikern.nocable") ? KERR_TIMEDOUT : dwmac_init(&fdt, &port);
        if (rc != KERR_OK) {
            kprintf("net: the wired card is not in use (rc %d: no cable, or minikern.nocable)\n", rc);
            return;
        }
        dwmac_address(mac);
        net_over_gmac = true;
        if (cmdline_has(boot_cmdline, "minikern.gmacdump")) {
            dwmac_dump_bringup();
        }
        knet_set_device_report(dwmac_report);
    }
    {
        /* **The sink is what the driver hands received frames to**, and it
         * comes back from `knet_init` — so it has to be captured, not
         * discarded as the virtio path could afford to. A GMAC with no sink
         * receives into its ring and delivers nothing. */
        static struct frame_sink sink;
        sink = knet_init(mac, port);
        if (net_over_gmac) {
            dwmac_set_sink(&sink);
        }
    }
    if (!net_over_gmac) {
        static const struct irq_handler handler = {.handle = on_net_interrupt, .name = "virtio_net_irq"};
        net_irq_armed = irq_register(virtio_net_irq(), &handler) == KERR_OK;
    } else {
        /* **The GMAC's own interrupt, which this device cannot do without.**
         * Polling from the housekeeping beat is enough for DHCP and not
         * enough for a blocking read: a thread in `recvfrom` has no
         * deadline, so under dynamic ticks nothing is scheduled, nothing
         * polls, and the reply sits in the ring while the only thread that
         * wants it waits for ever. Found exactly that way — the deadlock
         * detector fired on a user-space resolver that had already sent its
         * query. */
        static const struct irq_handler gmac = {.handle = on_gmac_interrupt, .name = "gmac1_irq"};
        uint32_t source = dwmac_irq();
        dwmac_report_filter();
        if (cmdline_has(boot_cmdline, "minikern.nettrace")) {
            dwmac_trace_destinations(true);
        }
        if (source != 0 && irq_register(source, &gmac) == KERR_OK) {
            net_irq_armed = true;
            dwmac_enable_rx_interrupt();
            kprintf("net: receive interrupt %u armed\n", source);
        } else {
            kprintf("net: **no interrupt for the GMAC (source %u); reads will only "
                    "complete while something else keeps the tick alive**\n",
                    source);
        }
    }
    if (net_over_gmac) {
        uint32_t mbit = 0;
        bool full = false;
        /* **Said before DHCP is attempted**, because a link that is down
         * makes every answer below a timeout, and "no lease" with no
         * mention of the cable is the least useful way to report that. */
        if (dwmac_link_up(&mbit, &full)) {
            kprintf("net: over the board's Ethernet, link up at %u Mbit %s duplex\n", mbit,
                    full ? "full" : "half");
        } else {
            kprintf("net: over the board's Ethernet, **link down** — DHCP will time out\n");
        }
    }
    /* **Tickless network** (ROADMAP §5): frames arrive by the device's
     * interrupt, and the stack is ticked only when one of its own timers is
     * due. The 10 ms poll stays for a device without its interrupt, and for
     * `minikern.netbeat`, the control. */
    {
        bool beat = cmdline_has(boot_cmdline, "minikern.netbeat");
        knet_set_tickless(!beat);
        if (beat || !net_irq_armed) {
            (void)timer_add_housekeeping_hook(poll_net_from_tick);
        }
    }
    bring_up_the_second_port(dtb);
    random_fill(&xid, sizeof xid);
    if (start_with_a_fixed_address()) {
        knet_report();
        return;
    }
    knet_start(xid);
    if (knet_wait_address(5000u) != KERR_OK) {
        kprintf("net: no address after 5 s — carrying on without one\n");
        report_no_address();
        return;
    }
    knet_report();
}

/* The board's pins.
 *
 * Reports what it found and nothing more: driving a pin is something only a
 * board can be asked to do, and a kernel that pokes at pins on a machine
 * whose schematic it has not seen is a kernel that shorts something. Under
 * an emulator there is no pin controller at all, which is said rather than
 * passed over — "no GPIO" and "GPIO I failed to find" must not look the
 * same. */
/* The clock generators, **before anything that needs a clock**.
 *
 * This used to be the first half of bringing up GPIO, which put it after
 * storage — so the SD controller asked to be switched on before the thing
 * that switches peripherals on existed, and reported "could not be clocked"
 * on a board where its clocks were perfectly available. A step that
 * everything else depends on belongs on its own, early. */
static void bring_up_clocks(uint64_t dtb) {
    struct fdt fdt;
    if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
        return;
    }
    if (crg_jh7110_init(&fdt) == 0) {
        kprintf("crg: no JH7110 clock generator in the device tree\n");
        return;
    }
    kprintf("crg: sys at %016llx, aon at %016llx\n", (unsigned long long)crg_base(CRG_SYS),
            (unsigned long long)crg_base(CRG_AON));
}

/* Roadmap §4: what the board's own Ethernet actually is, before a line of
 * driver is written for it. `minikern.gmac` asks.
 *
 * Here beside the other hardware bring-up because it needs the device tree
 * and clocks, and deliberately *before* a driver exists: the GMAC is a
 * larger block than the SD controller this tree already wrote twice, once
 * for the wrong register map. */
/* Roadmap §4: the board's own Ethernet brought up, as far as the link.
 *
 * `minikern.gmacup` asks. Stopping at the link is deliberate: it is the
 * point at which the clocks, the register mapping, MDIO and the PHY are all
 * known to work together, and every one of those was a separate wrong guess
 * before the probe measured it. Frames need descriptor rings, which is the
 * next step and has nothing left to discover. */
/* Where received frames go for the bring-up test: it prints the first few
 * and counts the rest. The frame is valid only during the call, which is
 * the port's contract, so anything kept would have to be copied — and
 * nothing here needs to be. */
static void show_frame(void *self, const uint8_t *frame, uint32_t len) {
    static uint32_t said;
    (void)self;
    if (said < 4u) {
        said++;
        kprintf("dwmac: frame of %u bytes, %02x:%02x:%02x:%02x:%02x:%02x -> "
                "%02x:%02x:%02x:%02x:%02x:%02x type %02x%02x\n",
                len, frame[6], frame[7], frame[8], frame[9], frame[10], frame[11], frame[0],
                frame[1], frame[2], frame[3], frame[4], frame[5], frame[12], frame[13]);
    }
}

static const struct frame_sink show_sink = {.frame = show_frame, .self = NULL};

static void bring_up_the_ethernet(uint64_t dtb) {
    struct fdt fdt;
    const struct netdev_port *port = NULL;
    uint32_t mbit = 0;
    bool full = false;
    if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
        kprintf("dwmac: no device tree\n");
        return;
    }
    dwmac_set_sink(&show_sink);
    if (dwmac_init(&fdt, &port) != KERR_OK) {
        kprintf("dwmac: not brought up\n");
        return;
    }
    if (!dwmac_link_up(&mbit, &full)) {
        return;
    }
    kprintf("dwmac: ready at %u Mbit %s duplex\n", mbit, full ? "full" : "half");
    /* **A frame the switch is obliged to answer.** An ARP request for this
     * board's own address, broadcast: anything on the segment that has that
     * address replies, and nothing does, so what comes back is whatever
     * else is talking — which on any real network is plenty. The point is
     * not the reply, it is that the receive path delivers *something*: a
     * link that is up and a ring that never fills means the rings are
     * wrong, and that is indistinguishable from a quiet network unless
     * something is sent to stir it. */
    if (port != NULL) {
        uint8_t arp[42];
        uint8_t mac[6];
        uint64_t sent = 0, got = 0, dropped = 0;
        dwmac_address(mac);
        for (uint32_t i = 0; i < sizeof arp; i++) {
            arp[i] = 0;
        }
        for (uint32_t i = 0; i < 6u; i++) {
            arp[i] = 0xffu;      /* to everybody */
            arp[6u + i] = mac[i]; /* from this board */
            arp[22u + i] = mac[i];
        }
        arp[12] = 0x08;
        arp[13] = 0x06; /* ARP */
        arp[14] = 0x00;
        arp[15] = 0x01; /* Ethernet */
        arp[16] = 0x08;
        arp[17] = 0x00; /* IPv4 */
        arp[18] = 6u;
        arp[19] = 4u;
        arp[21] = 0x01; /* request */
        /* **In loopback**, so the answer does not depend on who else is on
         * the wire. The frame the board sends is the frame it must receive,
         * and `show_frame` prints what came back for comparison. */
        dwmac_set_loopback(true);
        if (port->send(port->self, arp, sizeof arp) != KERR_OK) {
            kprintf("dwmac: the first frame was refused\n");
        }
        /* Polled for a while, because nothing interrupts yet. */
        for (uint32_t i = 0; i < 2000000u; i++) {
            (void)dwmac_poll();
        }
        dwmac_set_loopback(false);
        dwmac_counters(&sent, &got, &dropped);
        kprintf("dwmac: %llu sent, %llu received, %llu dropped; dma status %08x, "
                "last tx desc %08x\n",
                (unsigned long long)sent, (unsigned long long)got,
                (unsigned long long)dropped, dwmac_dma_status(), dwmac_last_tx_status());
    }
}

static void probe_the_ethernet(uint64_t dtb) {
    struct fdt fdt;
    if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
        kprintf("gmac: no device tree\n");
        return;
    }
    (void)dwmac_probe(&fdt);
}

static void bring_up_gpio(uint64_t dtb) {
    struct fdt fdt;
    uint32_t found;
    if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) != KERR_OK) {
        return;
    }
    if (!crg_present(CRG_SYS)) {
        kprintf("gpio: no clock generator, so no pin controller\n");
        return;
    }
    found = gpio_jh7110_init(&fdt);
    if (found == 0) {
        kprintf("gpio: no pin controller came up\n");
        return;
    }
    for (uint32_t i = 0; i < 2u; i++) {
        if (gpio_jh7110_path(i)[0] != '\0') {
            kprintf("gpio: %s at %016llx\n", gpio_jh7110_path(i),
                    (unsigned long long)gpio_jh7110_base(i));
        }
    }
    read_a_pin();
    dump_pin_registers();
    set_a_padcfg();
    gpio_jh7110_claim_on_direction(!cmdline_has(boot_cmdline, "minikern.gpio.noclaim"));
    report_pin_functions();
    give_a_pin_away();
    claim_pins();
    loopback_pins();
    drive_a_pin();
}

/* Drives a pin and reads it back.
 *
 * `minikern.gpio=<controller>:<pin>` sets the pin high, reads the
 * controller's input register, sets it low, and reads again — which on real
 * hardware is a loopback through the pad and the only way to show that a
 * write reached the pin rather than merely reaching a register.
 *
 * It is **opt-in and names the pin**, because driving one on a board whose
 * schematic the kernel has not seen is how a kernel shorts something: a pin
 * that is an input with a pull-up, or wired to a power-enable, does not
 * forgive being driven low. So the operator says which pin, having looked.
 *
 * This cannot run under an emulator — nothing models this controller — so a
 * machine without one says so and does nothing, which is the honest
 * outcome rather than a test that appears to pass. */
/* One `<controller>:<pin>` at `*at`, advancing past it and any comma. False
 * when there is no number there, which ends a list. */
static bool parse_pin(const char *spec, size_t len, uint32_t *at, uint32_t *controller,
                      uint32_t *pin) {
    uint32_t digits = 0;
    *controller = 0;
    *pin = 0;
    while (*at < len && spec[*at] >= '0' && spec[*at] <= '9') {
        *controller = *controller * 10u + (uint32_t)(spec[(*at)++] - '0');
        digits++;
    }
    *at += *at < len && spec[*at] == ':' ? 1u : 0u;
    while (*at < len && spec[*at] >= '0' && spec[*at] <= '9') {
        *pin = *pin * 10u + (uint32_t)(spec[(*at)++] - '0');
        digits++;
    }
    *at += *at < len && spec[*at] == ',' ? 1u : 0u;
    return digits > 0;
}

/* A single `<controller>:<pin>` from a named option. False when the option is
 * absent, so a caller can tell "not asked for" from "asked for pin 0". */
static bool pin_from_cmdline(const char *option, uint32_t *controller, uint32_t *pin) {
    size_t len = 0;
    const char *spec = cmdline_value(boot_cmdline, option, &len);
    uint32_t at = 0;
    if (spec == NULL) {
        return false;
    }
    return parse_pin(spec, len, &at, controller, pin);
}

/* Reads a pin without driving it.
 *
 * `minikern.gpio.read=<controller>:<pin>` — separate from driving one
 * because reading is safe on any pin and driving is not, and because there
 * is a pin on this board whose state is **known independently**: the SD
 * slot's card-detect line. The tree says `cd-gpios = <… 41 1>`, active low,
 * so with a card in the slot it must read low and with the slot empty it
 * must read high. That makes it the one GPIO check on real silicon whose
 * answer is not supplied by the thing being tested. */
static void report_one_pin(uint32_t controller, uint32_t pin) {
    bool high = false;
    int rc = gpio_jh7110_set_input(controller, pin);
    if (rc != KERR_OK) {
        kprintf("gpio: could not make controller %u pin %u an input (rc %d)\n", controller, pin,
                rc);
        return;
    }
    rc = gpio_jh7110_read(controller, pin, &high);
    if (rc != KERR_OK) {
        kprintf("gpio: could not read controller %u pin %u (rc %d)\n", controller, pin, rc);
        return;
    }
    kprintf("gpio: controller %u pin %u reads %s\n", controller, pin, high ? "high" : "low");
}

static void read_a_pin(void) {
    size_t len = 0;
    const char *spec = cmdline_value(boot_cmdline, "minikern.gpio.read", &len);
    uint32_t at = 0, controller = 0, pin = 0;
    if (spec == NULL) {
        return;
    }
    /* A list, because **one reading proves very little**: a register path
     * that returns the same value for every pin would pass a single check on
     * the card-detect line and mean nothing. Several pins that do not all
     * agree is the evidence that the reading is the pin's and not the
     * driver's. */
    while (parse_pin(spec, len, &at, &controller, &pin)) {
        report_one_pin(controller, pin);
    }
}

/* Drives one pin and reads another, with a wire between them.
 *
 * `minikern.gpio.loop=<controller>:<out>,<controller>:<in>` — the operator's
 * own suggestion, and a **strictly better test than a pad loopback**: a pad
 * loopback cannot distinguish a signal that reached the pin from a
 * controller that merely remembers what it was told, because both the write
 * and the read go through the same pin's logic. A jumper makes the two pins
 * independent, so a reading on the far pin is evidence that the level
 * physically left the near one and travelled down a wire.
 *
 * It also tests both directions at once — one pin configured as an output
 * and another as an input — and it tests them *against each other*, which
 * nothing inside the kernel can fake.
 *
 * Both levels are tried, because a pin stuck high reads correctly for half
 * the test, and that half is the one a hasty check runs. */
static void one_loopback(uint32_t out_ctrl, uint32_t out_pin, uint32_t in_ctrl, uint32_t in_pin) {
    uint32_t matched = 0;
    if (gpio_jh7110_set_input(in_ctrl, in_pin) != KERR_OK) {
        kprintf("gpio: could not make %u:%u an input\n", in_ctrl, in_pin);
        return;
    }
    for (uint32_t step = 0; step < 2u; step++) {
        bool want = step == 0, got = false;
        if (gpio_jh7110_set_output(out_ctrl, out_pin, want) != KERR_OK ||
            gpio_jh7110_read(in_ctrl, in_pin, &got) != KERR_OK) {
            kprintf("gpio: %u:%u -> %u:%u could not drive or read\n", out_ctrl, out_pin, in_ctrl,
                    in_pin);
            return;
        }
        matched += got == want ? 1u : 0u;
    }
    kprintf("gpio: %u:%u -> %u:%u  %s (%u of 2 levels)\n", out_ctrl, out_pin, in_ctrl, in_pin,
            matched == 2u ? "WIRE OK" : "MISMATCH", matched);
}

/* `minikern.gpio.claim=<controller>:<pin>[,...]`: gives each named pad to
 * GPIO and says what function it had — non-zero is a pad the firmware had
 * given to something else. Named, like every pin this file touches. */
/* `minikern.gpio.funcs`: every sys pad's function-select field, read-only —
 * the pads the firmware gave to a dedicated function, listed. */
static void report_pin_functions(void) {
    uint32_t offset = 0, shift = 0, word = 0, given = 0;
    if (!cmdline_has(boot_cmdline, "minikern.gpio.funcs")) {
        return;
    }
    for (uint32_t pin = 0; pin < JH7110_SYS_GPIOS; pin++) {
        if (gpio_jh7110_funcsel_of(pin, &offset, &shift) &&
            gpio_jh7110_peek(0, offset, &word) == KERR_OK && ((word >> shift) & 3u) != 0) {
            kprintf("gpio: 0:%u has function %u\n", pin, (word >> shift) & 3u);
            given++;
        }
    }
    kprintf("gpio: %u sys pad(s) given to a dedicated function\n", given);
}

/* `minikern.gpio.giveaway=<controller>:<pin>`: the claim's control — puts
 * the pad in function 1, away from GPIO, and reads the field back. A
 * loopback through that pin afterwards passes only if driving it claims
 * it back. Name a pin wired to nothing but its jumper. */
static void give_a_pin_away(void) {
    uint32_t controller = 0, pin = 0, was = 0, offset = 0, shift = 0, word = 0;
    if (!pin_from_cmdline("minikern.gpio.giveaway", &controller, &pin)) {
        return;
    }
    int rc = gpio_jh7110_select_function(controller, pin, 1u, &was);
    if (gpio_jh7110_funcsel_of(pin, &offset, &shift)) {
        (void)gpio_jh7110_peek(controller, offset, &word);
    }
    kprintf("gpio: %u:%u given to function 1 (rc %d): it was %u, it reads %u\n", controller, pin, rc,
            was, (word >> shift) & 3u);
}

static void claim_pins(void) {
    size_t len = 0;
    const char *spec = cmdline_value(boot_cmdline, "minikern.gpio.claim", &len);
    uint32_t at = 0, controller = 0, pin = 0, was = 0;
    while (spec != NULL && parse_pin(spec, len, &at, &controller, &pin)) {
        int rc = gpio_jh7110_claim(controller, pin, &was);
        kprintf("gpio: %u:%u had function %u, now GPIO (rc %d)\n", controller, pin, was, rc);
    }
}

static void loopback_pins(void) {
    size_t len = 0;
    const char *spec = cmdline_value(boot_cmdline, "minikern.gpio.loop", &len);
    uint32_t at = 0, out_ctrl = 0, out_pin = 0, in_ctrl = 0, in_pin = 0;
    if (spec == NULL) {
        return;
    }
    /* Pairs of pairs: each wire is tested in **both** directions, which also
     * proves a pin can be turned round from an output into an input — a
     * one-way test leaves half the driver unexercised and would pass on a
     * pin that is stuck in whichever mode it was first put into. */
    while (parse_pin(spec, len, &at, &out_ctrl, &out_pin) &&
           parse_pin(spec, len, &at, &in_ctrl, &in_pin)) {
        one_loopback(out_ctrl, out_pin, in_ctrl, in_pin);
    }
}

/* Drives each named pin and reads it back on itself.
 *
 * `minikern.gpio=<controller>:<pin>[,...]` — a list, so one boot can compare
 * several pins side by side. That comparison is the point: a pin that drives
 * and a pin that does not, in the same boot, localises a fault to the pad
 * rather than to the driver.
 *
 * It is **opt-in and names the pins**, because driving one on a board whose
 * schematic the kernel has not seen is how a kernel shorts something: a pin
 * that is an input with a pull-up, or wired to a power-enable, does not
 * forgive being driven low. So the operator says which pin, having looked.
 *
 * A self-readback is weaker evidence than a wire (`minikern.gpio.loop`): it
 * cannot separate "the level reached the pad" from "the controller remembers
 * what it was told". It is here for when there is no wire. */
/* Dumps a window of a pin controller's registers.
 *
 * `minikern.gpio.dump=<controller>:<word index>` prints 16 words from there.
 * It is **read-only**, and it exists because this driver drives a pin's
 * output registers without selecting the pad's function: on the board one
 * header pin could be driven and its neighbour could not. Which register
 * holds that selection is a thing to *measure* — by comparing the words
 * belonging to a pin that works against one that does not — rather than to
 * guess from a datasheet this kernel cannot check. A guess written to a pin
 * controller can drive a pad wired to something that does not forgive it. */
/* Sets one named pin's pad configuration.
 *
 * `minikern.gpio.padcfg=<controller>:<pin>:<value>` — an experiment, not a
 * feature. It exists because measuring showed a single pad-config bit
 * separating the one header pin that could be driven from three that could
 * not, and the only way to confirm which bit that is, is to set it and look.
 * Scoped to a named pin so the write cannot land on an unrelated pad. */
static void set_a_padcfg(void) {
    size_t len = 0;
    const char *spec = cmdline_value(boot_cmdline, "minikern.gpio.padcfg", &len);
    uint32_t at = 0, controller = 0, pin = 0, value = 0;
    if (spec == NULL || !parse_pin(spec, len, &at, &controller, &pin)) {
        return;
    }
    at += at < len && spec[at] == ':' ? 1u : 0u; /* the separator before the value */
    while (at < len && spec[at] >= '0' && spec[at] <= '9') {
        value = value * 10u + (uint32_t)(spec[at++] - '0');
    }
    kprintf("gpio: setting %u:%u padcfg to %02x\n", controller, pin, value);
    (void)gpio_jh7110_set_padcfg(controller, pin, value);
}

static void dump_pin_registers(void) {
    uint32_t controller = 0, first = 0;
    if (!pin_from_cmdline("minikern.gpio.dump", &controller, &first)) {
        return;
    }
    for (uint32_t i = 0; i < 16u; i += 4u) {
        uint32_t w[4] = {0, 0, 0, 0};
        for (uint32_t j = 0; j < 4u; j++) {
            (void)gpio_jh7110_peek(controller, (first + i + j) * 4u, &w[j]);
        }
        kprintf("gpio: +%04x  %08x %08x %08x %08x\n", (first + i) * 4u, w[0], w[1], w[2], w[3]);
    }
}

static void drive_one_pin(uint32_t controller, uint32_t pin) {
    uint32_t matched = 0;
    uint32_t pad = 0;
    if (gpio_jh7110_get_padcfg(controller, pin, &pad) == KERR_OK) {
        kprintf("gpio: %u:%u padcfg %02x\n", controller, pin, pad);
    }
    for (uint32_t step = 0; step < 2u; step++) {
        bool want = step == 0, got = false;
        int rc = gpio_jh7110_set_output(controller, pin, want);
        if (rc != KERR_OK) {
            kprintf("gpio: could not drive %u:%u (rc %d)\n", controller, pin, rc);
            return;
        }
        if (gpio_jh7110_read(controller, pin, &got) != KERR_OK) {
            kprintf("gpio: could not read %u:%u back\n", controller, pin);
            return;
        }
        kprintf("gpio: %u:%u drove %s, reads %s\n", controller, pin, want ? "high" : "low",
                got ? "high" : "low");
        matched += got == want ? 1u : 0u;
    }
    kprintf("gpio: %u:%u self-readback %s (%u of 2)\n", controller, pin,
            matched == 2u ? "OK" : "FAILED", matched);
    (void)gpio_jh7110_set_input(controller, pin);
}

static void drive_a_pin(void) {
    size_t len = 0;
    const char *spec = cmdline_value(boot_cmdline, "minikern.gpio", &len);
    uint32_t at = 0, controller = 0, pin = 0;
    if (spec == NULL) {
        return;
    }
    while (parse_pin(spec, len, &at, &controller, &pin)) {
        drive_one_pin(controller, pin);
    }
}

/* Runs the user-mode programs, if asked.
 *
 * `minikern.user=1` is the proof that user mode works: a program of its own
 * in an address space of its own, making syscalls, and a second one that
 * faults on purpose so that a **user** fault can be seen to end the process
 * rather than the kernel. */
extern const char user_program_start[], user_program_end[];
extern const char user_faulter_start[], user_faulter_end[];
extern const char user_execone_start[], user_execone_end[];
extern const char user_spin_start[], user_spin_end[];
extern const char user_nice_start[], user_nice_end[];
extern const char user_pin_start[], user_pin_end[];
extern const char user_rt_start[], user_rt_end[];
extern const char user_hostile_start[], user_hostile_end[];
extern const char user_wait_start[], user_wait_end[];
extern const char user_pgrp_start[], user_pgrp_end[];
extern const char user_term_start[], user_term_end[];
extern const char user_uid_start[], user_uid_end[];
extern const char user_privsep_start[], user_privsep_end[];
extern const char user_aslr_start[], user_aslr_end[];
extern const char user_klogdev_start[], user_klogdev_end[];
extern const char user_rlimit_start[], user_rlimit_end[];
extern const char user_mremap_start[], user_mremap_end[];
extern const char user_mapflags_start[], user_mapflags_end[];
extern const char user_endsib_start[], user_endsib_end[];
extern const char user_huge_start[], user_huge_end[];
extern const char user_filemap_start[], user_filemap_end[];
extern const char user_tstp_start[], user_tstp_end[];
extern const char user_swap_start[], user_swap_end[];
extern const char user_pressure_start[], user_pressure_end[];
extern const char user_regs_start[], user_regs_end[];
extern const char user_dontneed_start[], user_dontneed_end[];
extern const char user_mapchurn_start[], user_mapchurn_end[];

/* The three numbers that tell how a mapping's pages were paid for: on first
 * touch, up front because the caller asked, and re-pointed by a move. They
 * are what turn "demand paging works" and "nothing is copied" into
 * measurements rather than claims, so they are printed together. */
static void report_swap(void);

/* Whether swap is on at all: a swap file was attached. */
static bool swap_has_slots(void) {
    uint32_t slots = 0, used = 0;
    uint64_t written = 0, read_back = 0;
    swap_report(&slots, &used, &written, &read_back);
    return slots > 0;
}

/* `minikern.threads`: what was left running when the first program ended
 * — the state of a child that hung. */
static void report_threads_if_asked(void) {
    if (cmdline_has(boot_cmdline, "minikern.threads")) {
        sched_report_threads();
    }
}

static void report_mapping_counters(void) {
    kprintf("mem: %llu frames freed by unmapping\n", (unsigned long long)uspace_freed_frames());
    kprintf("mmu: %llu identity addresses converted after the switch\n",
            (unsigned long long)mmu_identity_conversions());
    kprintf("mem: %llu transparent huge pages, %llu megapages split, %llu from a file\n",
            (unsigned long long)uspace_transparent_pages(),
            (unsigned long long)uspace_split_megapages(),
            (unsigned long long)uspace_file_megapages());
    if (swap_has_slots()) {
        report_swap(); /* whatever ran, the only evidence of what swap did */
    }
    kprintf("mem: %llu pages backed on demand, %llu populated up front, %llu moved by mremap,"
            " %llu huge, %llu from a file\n",
            (unsigned long long)uspace_demand_pages(), (unsigned long long)uspace_populated_pages(),
            (unsigned long long)uspace_moved_pages(), (unsigned long long)uspace_huge_pages(),
            (unsigned long long)uspace_file_pages());
    /* **Whether the program discards memory at all**, which decides whether
     * honouring `MADV_DONTNEED` is on its path or beside it. A runtime's
     * scavenger is the only thing that calls it, and a zero here says a
     * whole explanation does not apply to this run — which is worth seeing
     * in every report rather than inferred from its absence. */
    kprintf("mem: %llu pages given up on advice\n",
            (unsigned long long)uspace_discarded_pages());
    kprintf("mem: %llu shared device pages mapped, %u made copy-on-write by mprotect\n",
            (unsigned long long)uspace_shared_pages(), uspace_protect_kept_cow());
    {
        uint64_t refreshes = 0, last_us = 0;
        display_jh7110_refresh_stats(&refreshes, &last_us);
        if (refreshes != 0) {
            kprintf("display: %llu framebuffer flushes, the last took %llu us\n",
                    (unsigned long long)refreshes, (unsigned long long)last_us);
        }
    }
}

/* Whether the kernel had to catch a thread mid-flight on another hart, and
 * how long it took. Printed rather than asserted: a zero count means the
 * race was not provoked, and that is as important to see as a non-zero one
 * is — a test that cannot tell the two apart proves nothing. */
static void report_await(void) {
    uint32_t caught = 0;
    uint64_t worst = 0;
    sched_await_report(&caught, &worst);
    {
        uint32_t pokes = 0, wakes = 0, loops = 0;
        sched_await_detail(&pokes, &wakes, &loops);
        kprintf("sched: waited for %u thread(s) to leave a hart, worst %llu us\n", caught,
                (unsigned long long)worst);
        kprintf("sched:   %u pokes aimed, %u woken by a departure, %u looks, %llu pokes taken\n",
                pokes, wakes, loops, (unsigned long long)trap_software_interrupts());
    }
}

static void run_one_user_program(const char *name, const char *from, const char *to) {
    struct uproc *proc = uspace_alloc();
    int64_t status;
    int rc;
    if (proc == NULL) {
        kprintf("uspace: no free process slot for %s\n", name);
        return;
    }
    /* Through integers, not as pointers. `from` and `to` are two separate
     * linker symbols, and subtracting pointers that the standard cannot see
     * into one array is undefined behaviour however reliably it works — they
     * do bound one section here, but the compiler is not told that. Casting
     * first makes it ordinary integer arithmetic. */
    rc = uspace_build(proc, from, (uint32_t)((uintptr_t)to - (uintptr_t)from));
    if (rc != KERR_OK) {
        kprintf("uspace: could not build %s (rc %d)\n", name, rc);
        uspace_release(proc);
        return;
    }
    status = uspace_run(proc);
    kprintf("uspace: %s exited with %lld after %llu syscalls\n", name, (long long)status,
            (unsigned long long)uspace_syscalls());
    uspace_destroy(proc);
    uspace_release(proc);
}

/* Deadlines armed behind the clock, and whether the interrupt still came. */
static void report_past_arms(void) {
    struct sched_past_arm_report r;
    sched_past_arms(&r);
    kprintf("sched: %llu deadlines armed already past (worst %llu us behind); %llu followed "
            "by a tick, worst %llu us later\n",
            (unsigned long long)r.arms, (unsigned long long)r.worst_behind_us,
            (unsigned long long)r.fired, (unsigned long long)r.worst_fire_us);
    kprintf("sched:   %llu re-armed before the tick; worst behind by source: slice %llu us, "
            "beat %llu us, sleeper %llu us\n",
            (unsigned long long)r.superseded, (unsigned long long)r.worst_behind_by_source_us[0],
            (unsigned long long)r.worst_behind_by_source_us[1],
            (unsigned long long)r.worst_behind_by_source_us[2]);
}


/* What each hart actually did.
 *
 * The measurement that distinguishes "four harts are available" from "four
 * harts were used". A hart that never switched to a thread never ran one —
 * and on the architecture this migrated from, the equivalent check was
 * satisfiable by a core that had never left its idle loop, which is why
 * this counts switches rather than asking whether a hart is up. */
static void report_detectors(void);

/* Each hart's timer interrupts at the start of a measurement, so the end
 * can report the **window's** count. `report_hart_usage` counts from boot,
 * which folds the boot hart's periodic start-up and the idle harts' whole
 * life into a figure meant for one busy thread (ROADMAP §8). */
static uint64_t interrupts_at_snapshot[SMP_MAX_HARTS];

static void snapshot_interrupts(void) {
    for (uint32_t i = 0; i < smp_hart_count() && i < SMP_MAX_HARTS; i++) {
        interrupts_at_snapshot[i] = timer_interrupts_of(i);
    }
}

/* `<what>: timer interrupts in the window by hart: <id>=<n> ...`, with each
 * hart's switches in the window beside it so the busy one can be told. */
static void report_interrupts_since_snapshot(const char *what) {
    kprintf("%s: timer interrupts in the window by hart:", what);
    for (uint32_t i = 0; i < smp_hart_count() && i < SMP_MAX_HARTS; i++) {
        kprintf(" %llu=%llu", (unsigned long long)smp_hart(i)->id,
                (unsigned long long)(timer_interrupts_of(i) - interrupts_at_snapshot[i]));
    }
    kprintf("\n");
}

static void report_hart_usage(void) {
    report_detectors();
    {
        uint64_t sleeps = 0, average = 0, worst = 0;
        sched_sleep_report(&sleeps, &average, &worst);
        {
            uint32_t busiest = 0;
            uint64_t times = 0;
            signal_busiest(&busiest, &times);
            kprintf("signal: %llu delivered (most often %u, %llu times), %llu frames"
                    " overwritten\n",
                    (unsigned long long)signal_delivered(), busiest, (unsigned long long)times,
                    (unsigned long long)signal_clobbered_frames());
        }
        kprintf("sched: %llu sleeps, woken %llu us late on average, %llu us at worst\n",
                (unsigned long long)sleeps, (unsigned long long)average,
                (unsigned long long)worst);
        /* Both must be zero. A missed poke is a wake-up that a timeout
         * rescued; a lost deadline is one nothing would have rescued. */
        kprintf("sched: %u missed pokes, %u lost deadlines\n", sched_missed_pokes(),
                sched_lost_deadlines());
        report_past_arms();
    }
    kprintf("smp: switches/ticks by hart:");
    for (uint32_t i = 0; i < smp_hart_count(); i++) {
        const struct smp_hart *h = smp_hart(i);
        kprintf(" %llu=%u/%llut", (unsigned long long)h->id, sched_hart_switches(i),
                (unsigned long long)timer_ticks_of(i));
    }
    kprintf("\n");
}

/* Runs a real program: an ELF read off the filesystem, loaded at the
 * addresses its own headers name, started with the state a C runtime
 * expects. This is the path a Go binary will take. */
/* The largest `/init` this will read.
 *
 * **Sixteen megabytes, because a Go init with its symbols is five.** Four
 * was chosen when the only thing being loaded was a hand-written test
 * program, and a real userland walked into it: the board answered EFBIG and
 * the whole boot stopped at a number nobody had revisited. `execve`'s own
 * limit is eight, so this being smaller meant init had a tighter bound than
 * the programs it starts — which is the wrong way round. */
#define INIT_MAX_BYTES (16u * 1024u * 1024u)

/* Exercises the write path, which had never been run at all.
 *
 * **`xfs_create` had no caller.** Create, unlink and write were written,
 * compiled and reachable from nothing — so "writing works for the simple
 * cases" was a statement about the code existing. This is the test that
 * turns it into a statement about behaviour, and it is a board test because
 * the filesystem it writes to is a RAM disk the boot loader fetched
 * (`minikern.disk=ram`): the image is discarded at the next power cycle, so
 * a test that corrupts it costs nothing and the operator's card is never
 * touched.
 *
 * The sequence is chosen so that each step checks what the previous one
 * claimed, rather than only its return value: a file is created and read
 * back, linked and found under both names with a count of two, renamed and
 * found under neither the old name nor the replaced one, and unlinked once
 * — after which the *other* name must still read the same bytes, which is
 * the whole point of a link count and the case `unlink` used to refuse.
 *
 * Each step prints its own line, because "the write test failed" is not
 * something anybody can act on.
 */
static bool wrote_and_checked(const char *what, int rc) {
    kprintf("fswrite: %-28s %s (rc %d)\n", what, rc == KERR_OK ? "ok" : "FAILED", rc);
    return rc == KERR_OK;
}

/* **A symlink written and read back as a symlink.**
 *
 * The round trip is the test, not the creation: an inode whose mode says
 * link and whose data is the target is easy to write and easy to write
 * *wrong* — the format byte left saying EXTENTS, or the size left at zero —
 * and either produces something `xfs_repair` offers to delete while every
 * creation call still reports success. Reading it back through the ordinary
 * path is what proves the two sides agree.
 *
 * A relative target on purpose: `../bin/sh` is the ordinary case and the one
 * a path-validating copy-in would have rejected. */
static int symlink_round_trip(void) {
    const char *target = "../bin/sh";
    char got[64];
    uint32_t n = 0;
    int rc = xfsmount_symlink("/w_link", target);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfsmount_readlink("/w_link", got, sizeof got, &n);
    if (rc != KERR_OK) {
        return rc;
    }
    if (n != 9u) {
        kprintf("fswrite:   the target came back %u bytes, want 9\n", n);
        return KERR_INVAL;
    }
    for (uint32_t i = 0; i < n; i++) {
        if (got[i] != target[i]) {
            kprintf("fswrite:   the target differs at byte %u\n", i);
            return KERR_INVAL;
        }
    }
    return KERR_OK;
}

/* A target too long for the inode is refused rather than half-written.
 *
 * The bound is the literal area, so the test asks the filesystem for its own
 * limit instead of quoting a number that changes with the inode size. */
static int long_target_refused(void) {
    char target[600];
    uint32_t max = xfsmount_symlink_limit();
    uint32_t len = max + 1u < sizeof target ? max + 1u : (uint32_t)sizeof target - 1u;
    int rc;
    if (max == 0 || len <= max) {
        return KERR_OK; /* no mount, or an inode big enough that this cannot be tested */
    }
    for (uint32_t i = 0; i < len; i++) {
        target[i] = 'x';
    }
    target[len] = '\0';
    rc = xfsmount_symlink("/w_toolong", target);
    if (rc == KERR_OK) {
        kprintf("fswrite:   a %u-byte target was accepted past a %u-byte limit\n", len, max);
        return KERR_INVAL;
    }
    return KERR_OK;
}

/* readlink on a regular file is EINVAL, which is the check that stops a
 * caller mistaking a file's contents for a link's target. */
static int readlink_refuses_a_file(void) {
    char got[32];
    uint32_t n = 0;
    int rc = xfsmount_readlink("/w1", got, sizeof got, &n);
    if (rc == KERR_OK) {
        kprintf("fswrite:   readlink returned %u bytes for a regular file\n", n);
        return KERR_INVAL;
    }
    return KERR_OK;
}

/* A rename through the path-level call, which is the one a program reaches.
 *
 * The write self-test already renames through the filesystem's own call; this
 * exercises the layer above it — the one that splits two paths into two
 * directories and two leaves, holds two directory inodes at once, and is
 * where a frame-size refusal or a mixed-up argument order would live. The
 * old name must be gone *and* the new one present: either alone is a bug
 * that reads as success.
 */
static int rename_moves_a_name(void) {
    uint8_t *bytes = NULL;
    uint32_t size = 0;
    uint32_t mode = 0;
    uint64_t fsize = 0;
    uint32_t nlink = 0;
    int rc = xfsmount_rename_path("/w_link", "/w_moved");
    if (rc != KERR_OK) {
        return rc;
    }
    if (xfsmount_stat_full("/w_link", &mode, &fsize, &nlink) == KERR_OK) {
        kprintf("fswrite:   the old name is still there after a rename\n");
        return KERR_INVAL;
    }
    rc = xfsmount_stat_full("/w_moved", &mode, &fsize, &nlink);
    if (rc != KERR_OK) {
        kprintf("fswrite:   the new name is not there after a rename\n");
        return rc;
    }
    (void)bytes;
    (void)size;
    return KERR_OK;
}

/* **A file whose extent map needs a level of nodes.** Every other block of
 * `/w_tall` is written, so each block is an extent of its own wherever the
 * allocator puts it; 7,000 are more than a 512-byte inode's root and one
 * level of leaves can name (20 x 251 on v5, 25 x 254 on v4) with 512-byte
 * inodes. The suite pins the level those cases reach; a writer that
 * refused, or lost extents, fails here on any inode size. */
#define TALL_EXTENTS 7000u

/* Block `i` of `/w_tall`: bytes that differ per block and per position. */
static void tall_fill(uint8_t *block, uint32_t i) {
    for (uint32_t j = 0; j < 4096u; j++) {
        block[j] = (uint8_t)(i * 7u + j);
    }
}

/* The 4 KiB of `/w_tall` at `off` hold `want` (zeroes when NULL). */
static int tall_holds(uint64_t off, const uint8_t *want) {
    static uint8_t got[4096];
    int rc = xfsmount_read_at("w_tall", off, got, sizeof got);
    for (uint32_t j = 0; rc == KERR_OK && j < sizeof got; j++) {
        rc = got[j] == (want != NULL ? want[j] : 0u) ? KERR_OK : KERR_IO;
    }
    return rc;
}

/* Block `i` reads back as written, and the hole after it — every block but
 * the last has one — as zeroes. */
static int tall_reads_back(uint32_t i) {
    static uint8_t want[4096];
    int rc;
    tall_fill(want, i);
    rc = tall_holds((uint64_t)i * 8192u, want);
    if (rc == KERR_OK && i + 1u < TALL_EXTENTS) {
        rc = tall_holds((uint64_t)i * 8192u + 4096u, NULL);
    }
    if (rc != KERR_OK) {
        kprintf("fswrite:   /w_tall block %u read back wrong (rc %d)\n", i, rc);
    }
    return rc;
}

static int tall_file_round_trips(void) {
    static uint8_t block[4096];
    uint32_t extents = 0, level = 0;
    int rc = xfsmount_create("w_tall", 0100644);
    for (uint32_t i = 0; rc == KERR_OK && i < TALL_EXTENTS; i++) {
        tall_fill(block, i);
        rc = xfsmount_write("w_tall", (uint64_t)i * 8192u, block, sizeof block);
    }
    rc = rc != KERR_OK ? rc : xfsmount_fork_shape("w_tall", &extents, &level);
    kprintf("fswrite:   /w_tall has %u extents, root level %u (rc %d)\n", extents, level, rc);
    /* A b-tree holding all of them; its height depends on the inode size
     * (level 2 with 512-byte inodes, which the board suite pins; level 1
     * with larger ones, whose root names more leaves). */
    rc = rc != KERR_OK ? rc : (extents == TALL_EXTENTS && level >= 1u ? KERR_OK : KERR_IO);
    rc = rc != KERR_OK ? rc : tall_reads_back(0);
    rc = rc != KERR_OK ? rc : tall_reads_back(TALL_EXTENTS / 2u);
    rc = rc != KERR_OK ? rc : tall_reads_back(TALL_EXTENTS - 1u);
    return rc != KERR_OK ? rc : xfsmount_unlink("w_tall");
}

/* A mode written and read back, which is the whole of chmod working.
 *
 * The permission bits only: the read compares against `0777` of the mode,
 * because the type bits are not the caller's to set and a test that compared
 * the whole word would fail for the right reason and look like the wrong
 * one. */
/* **There is no cwd test here, and this is the fourth time that mattered.**
 *
 * This self-test runs during boot with no current *process*: `uspace_current()`
 * is NULL, so a working directory cannot be set and a relative path has
 * nothing to resolve against. A version of this test ran, reported that it
 * could not run, and still printed `ok` — a pass that proves nothing, which
 * is worse than an absence.
 *
 * The pattern is now plain and worth stating once: **this self-test can
 * exercise filesystem operations and not process ones.** The seek test, the
 * umask test and this one all failed or lied for the same reason. Anything
 * that reads the current process — a descriptor, a credential, a working
 * directory — belongs in a user-mode test, and `minikern.execone` is the
 * pattern for one.
 *
 * What *is* tested below needs no process: the dot-component refusal, which
 * holds whatever the working directory is.
 */

/* **A dot component is refused, and that is deliberate.** Collapsing `..`
 * textually is the classic way out of a sandbox, because a `..` through a
 * symlink does not mean what the path says. Until the resolver understands
 * the tree, anything containing a dot component is `ENOENT` — and a test
 * that asserts the refusal is what stops someone "fixing" it with a string
 * operation. */
static int dots_are_refused(void) {
    uint32_t mode = 0;
    uint64_t size = 0;
    uint32_t nlink = 0;
    if (syscall_resolve_for_test("../w1", &mode, &size, &nlink) == KERR_OK) {
        kprintf("fswrite:   a path with .. was resolved\n");
        return KERR_INVAL;
    }
    if (syscall_resolve_for_test("./w1", &mode, &size, &nlink) == KERR_OK) {
        kprintf("fswrite:   a path with . was resolved\n");
        return KERR_INVAL;
    }
    return KERR_OK;
}

/* **The accounting is the test, not the size.** Setting `di_size` is one
 * line; the part that corrupts quietly is the free-block count, because a
 * filesystem whose counter disagrees with its allocation groups mounts,
 * reads and writes perfectly and is condemned by `xfs_repair` later. So this
 * writes enough to own several blocks, truncates to nothing, and asserts
 * that the volume's free count went *up* by what the file owned. */
static int truncate_frees_blocks(void) {
    static uint8_t body[32768];
    struct xfs_counters before = {0};
    struct xfs_counters after = {0};
    uint32_t mode = 0;
    uint64_t size = 0;
    uint32_t nlink = 0;
    int rc;
    for (uint32_t i = 0; i < sizeof body; i++) {
        body[i] = (uint8_t)i;
    }
    rc = xfsmount_write_at("/", "w_trunc", 0, body, (uint32_t)sizeof body);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfsmount_counters("/", &before);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfsmount_truncate_path("/w_trunc", 0);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfsmount_counters("/", &after);
    if (rc != KERR_OK) {
        return rc;
    }
    if (after.free_blocks <= before.free_blocks) {
        kprintf("fswrite:   truncating 32K freed nothing: %llu then %llu blocks free\n",
                (unsigned long long)before.free_blocks, (unsigned long long)after.free_blocks);
        return KERR_INVAL;
    }
    rc = xfsmount_stat_full("/w_trunc", &mode, &size, &nlink);
    if (rc != KERR_OK) {
        return rc;
    }
    if (size != 0) {
        kprintf("fswrite:   after truncating to 0 the size is %llu\n", (unsigned long long)size);
        return KERR_INVAL;
    }
    return KERR_OK;
}

/* **Rounding up, which is where the data would be lost.** A file of one
 * byte still owns the block holding it, so truncating a larger file down to
 * one byte must free everything *after* that block and not the block
 * itself. Rounding down would free it, and the byte the caller kept would
 * read back as zero — a loss that looks like success. */
static int truncate_rounds_up(void) {
    static uint8_t body[8192];
    uint8_t got[4] = {0};
    uint8_t *bytes = NULL;
    uint32_t read = 0;
    int rc;
    for (uint32_t i = 0; i < sizeof body; i++) {
        body[i] = 'A';
    }
    rc = xfsmount_write_at("/", "w_round", 0, body, (uint32_t)sizeof body);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfsmount_truncate_path("/w_round", 1);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfsmount_read_file("/w_round", 64u, &bytes, &read);
    if (rc != KERR_OK) {
        return rc;
    }
    got[0] = read > 0 ? bytes[0] : 0;
    kfree(bytes);
    if (read != 1 || got[0] != 'A') {
        kprintf("fswrite:   after truncating to 1 the file is %u bytes starting %02x\n", read,
                got[0]);
        return KERR_INVAL;
    }
    return KERR_OK;
}

/* Growing allocates nothing: a hole is the absence of an extent, so a
 * truncate past the end must not cost blocks. The free count staying put is
 * the assertion — a version that filled the gap would turn a one-line call
 * into as many writes as the gap is long. */
static int truncate_grows_sparsely(void) {
    struct xfs_counters before = {0};
    struct xfs_counters after = {0};
    int rc = xfsmount_counters("/", &before);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfsmount_truncate_path("/w_round", 1u << 20);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfsmount_counters("/", &after);
    if (rc != KERR_OK) {
        return rc;
    }
    if (after.free_blocks != before.free_blocks) {
        kprintf("fswrite:   growing to 1M cost %llu blocks\n",
                (unsigned long long)(before.free_blocks - after.free_blocks));
        return KERR_INVAL;
    }
    return KERR_OK;
}

/* **The test that stops `umask` being a stored number nobody reads.**
 *
 * A per-process field that nothing consults is the failure this tree has
 * recorded seven times, and the only defence is a test that asserts what a
 * created file's mode actually is. The mask is installed by the composition
 * root, so this exercises the whole path: the field, the installed reader,
 * and the create.
 *
 * `0022` is the ordinary mask and `0666 & ~0022` is `0644`, which is what
 * every Unix gives a new file. Zero afterwards, because the rest of this
 * self-test expects what it always got.
 */
static uint32_t test_umask_source(void) {
    return 0022u;
}

static int umask_is_consulted(void) {
    uint32_t mode = 0;
    uint64_t size = 0;
    uint32_t nlink = 0;
    int rc;
    /* **The mask is installed rather than set on a process**, because this
     * self-test has no current process — `uspace_current()` is NULL here, so
     * setting a process field does nothing and the first version of this
     * test failed for that reason rather than for a real one. Installing a
     * source exercises what lives in the filesystem: `create_permissions`
     * and the create path. The process field and its reader are three lines
     * and are checked by the syscall's own contract. */
    xfsmount_set_umask_source(test_umask_source);
    rc = xfsmount_write_at("/", "w_umask", 0, "x", 1u);
    xfsmount_set_umask_source(uspace_current_umask);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfsmount_stat_full("/w_umask", &mode, &size, &nlink);
    if (rc != KERR_OK) {
        return rc;
    }
    if ((mode & 07777u) != 0644u) {
        kprintf("fswrite:   a create under umask 022 gave mode %o, want 644\n", mode & 07777u);
        return KERR_INVAL;
    }
    return KERR_OK;
}

/* `statfs`'s counters, checked for being *real* rather than for a value.
 *
 * The block count is the filesystem's own and the free count must be less
 * than it and more than zero — a fixture with a few files in it is neither
 * empty nor full. Asserting an exact number would pin the fixture's
 * contents, which is not what this is about.
 */
static int statfs_is_real(void) {
    struct xfs_counters c = {0};
    int rc = xfsmount_counters("/", &c);
    if (rc != KERR_OK) {
        return rc;
    }
    if (c.blocksize != 4096u || c.blocks == 0) {
        kprintf("fswrite:   statfs says %llu blocks of %u bytes\n",
                (unsigned long long)c.blocks, c.blocksize);
        return KERR_INVAL;
    }
    if (c.free_blocks == 0 || c.free_blocks >= c.blocks) {
        kprintf("fswrite:   statfs says %llu of %llu blocks free\n",
                (unsigned long long)c.free_blocks, (unsigned long long)c.blocks);
        return KERR_INVAL;
    }
    return KERR_OK;
}

/* **Why there is no seek test here**, and where one belongs.
 *
 * `lseek` and `fsync` are implemented, and the obvious place to prove them
 * looked like this self-test. It is the wrong place: this runs during boot
 * with no current *process*, so `table_of_current()` is NULL and
 * `fd_install` answers `KERR_BADF` — every descriptor-based operation fails
 * here for a reason that has nothing to do with the operation. The first
 * attempt failed with exactly that and read as a broken seek.
 *
 * Anything fd-based has to be tested from user mode, where there is a
 * descriptor table. `minikern.execone` is the pattern: a small assembly
 * program that makes the syscalls and reports. That is the right home for a
 * seek test and it is not written yet — which is said here rather than left
 * as a gap somebody has to rediscover.
 */

/* The attribute tests' own file.
 *
 * **Created here rather than borrowed.** The first version used `/w1`, which
 * an earlier step in this self-test unlinks — so the mode test failed with
 * ENOENT and looked like a broken chmod. A test that depends on another
 * test's leftovers is a test that reports the wrong thing. */
static int make_attr_subject(void) {
    return xfsmount_write_at("/", "w_attr", 0, "x", 1u);
}

static int chmod_round_trip(void) {
    uint32_t mode = 0;
    uint64_t size = 0;
    uint32_t nlink = 0;
    int rc = make_attr_subject();
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfsmount_chmod_path("/w_attr", 0640u);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfsmount_stat_full("/w_attr", &mode, &size, &nlink);
    if (rc != KERR_OK) {
        return rc;
    }
    if ((mode & 07777u) != 0640u) {
        kprintf("fswrite:   the mode came back %o, want 640\n", mode & 07777u);
        return KERR_INVAL;
    }
    return KERR_OK;
}

/* **The check that matters more than the round trip.** A caller passing a
 * whole mode word must not be able to turn a regular file into a directory
 * or a symlink: the type bits come from disk and the caller's are masked
 * away. Asking for a directory's type on a regular file and finding it still
 * a regular file is what proves that. */
static int chmod_keeps_the_type(void) {
    uint32_t mode = 0;
    uint64_t size = 0;
    uint32_t nlink = 0;
    int rc = xfsmount_chmod_path("/w_attr", 0040755u); /* S_IFDIR | 0755 */
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfsmount_stat_full("/w_attr", &mode, &size, &nlink);
    if (rc != KERR_OK) {
        return rc;
    }
    if ((mode & 0170000u) != 0100000u) {
        kprintf("fswrite:   the type became %o; a chmod changed what the file is\n",
                mode & 0170000u);
        return KERR_INVAL;
    }
    if ((mode & 07777u) != 0755u) {
        kprintf("fswrite:   the permissions came back %o, want 755\n", mode & 07777u);
        return KERR_INVAL;
    }
    return KERR_OK;
}

/* An owner written and read back, including the -1 convention: changing the
 * group alone must leave the owner where it was, which is the case a
 * version that always wrote both would break silently. */
static int chown_round_trip(void) {
    uint32_t uid = 0;
    uint32_t gid = 0;
    int rc = xfsmount_chown_path("/w_attr", 1000u, 1001u);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfsmount_owner_of("/w_attr", &uid, &gid);
    if (rc != KERR_OK) {
        return rc;
    }
    if (uid != 1000u || gid != 1001u) {
        kprintf("fswrite:   the owner came back %u:%u, want 1000:1001\n", uid, gid);
        return KERR_INVAL;
    }
    rc = xfsmount_chown_path("/w_attr", XFS_OWNER_UNCHANGED, 1002u);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfsmount_owner_of("/w_attr", &uid, &gid);
    if (rc != KERR_OK) {
        return rc;
    }
    if (uid != 1000u || gid != 1002u) {
        kprintf("fswrite:   after changing only the group: %u:%u, want 1000:1002\n", uid, gid);
        return KERR_INVAL;
    }
    return KERR_OK;
}

static int read_back(const char *name, const char *want, uint32_t len) {
    uint8_t *bytes = NULL;
    uint32_t size = 0;
    char path[64];
    uint32_t n = 0;
    int rc;
    path[n++] = '/';
    while (name[n - 1u] != '\0' && n + 1u < sizeof path) {
        path[n] = name[n - 1u];
        n++;
    }
    path[n] = '\0';
    rc = xfsmount_read_file(path, INIT_MAX_BYTES, &bytes, &size);
    if (rc != KERR_OK) {
        return rc;
    }
    /* **Which part was wrong, not merely that something was.** A single
     * `KERR_IO` for "not found", "wrong length" and "wrong bytes" sends the
     * next person to read three different pieces of code. */
    if (size != len) {
        kprintf("fswrite: %s is %u bytes, wanted %u\n", path, size, len);
        kfree(bytes);
        return KERR_IO;
    }
    for (uint32_t i = 0; i < len; i++) {
        if (bytes[i] != (uint8_t)want[i]) {
            kprintf("fswrite: %s differs at byte %u: 0x%x not 0x%x\n", path, i, bytes[i],
                    (uint8_t)want[i]);
            kfree(bytes);
            return KERR_IO;
        }
    }
    kfree(bytes);
    return KERR_OK;
}

/* Fills a directory until it must change shape, then empties it.
 *
 * **The step that proves the conversion.** A shortform directory lives in
 * its inode and holds about ten names; past that it has to become a block
 * directory, and this kernel used to answer `KERR_NOSPC` and stop. Forty
 * names is comfortably past the boundary, so the conversion happens in the
 * middle of the loop without the test having to know where — and then every
 * name is read back *after* all of them are added, because a conversion
 * that loses the entries it was converting would otherwise pass.
 *
 * Removing them again matters as much: a block directory's entries leave
 * free spans behind, and the next addition has to reuse one. The second
 * pass of adds is what tests that.
 */
/* How many names to add.
 *
 * Past shortform's dozen, so the directory must become a block directory.
 * Past the sixty-odd free inodes a fresh filesystem's first chunk holds, so
 * the inode allocator must make a **second chunk**. And past the hundred
 * and twenty a single block holds, so the directory must become a **leaf**
 * directory. Each of those was a gap this number found by being raised:
 * twenty stopped at shortform, sixty at an allocator that would not grow,
 * two hundred at a directory that could not leave one block, four hundred
 * at a leaf directory that could not have a second data block, and seven
 * hundred at a leaf whose hashes no longer fit in one block, and twelve
 * hundred at a node directory whose two leaves were themselves full.
 * Asking for more than the last run managed is how a test finds the next
 * thing rather than confirming the last one. */
#define NAMES 1200u

static int grow_a_directory(void) {
    char name[8] = "g00";
    uint64_t ino = 0;
    uint32_t links = 0;
    for (uint32_t pass = 0; pass < 2u; pass++) {
        for (uint32_t i = 0; i < NAMES; i++) {
            name[1] = (char)('0' + i / 10u);
            name[2] = (char)('0' + i % 10u);
            int rc = xfsmount_create(name, 0100644u);
            if (rc != KERR_OK) {
                kprintf("fswrite:   pass %u: create %s failed (rc %d)\n", pass, name, rc);
                xfsmount_root_shape();
                return rc;
            }
        }
        for (uint32_t i = 0; i < NAMES; i++) {
            name[1] = (char)('0' + i / 10u);
            name[2] = (char)('0' + i % 10u);
            int rc = xfsmount_inode_of(name, &ino, &links);
            if (rc != KERR_OK) {
                kprintf("fswrite:   pass %u: %s is not there (rc %d)\n", pass, name, rc);
                return rc;
            }
        }
        for (uint32_t i = 0; i < NAMES; i++) {
            name[1] = (char)('0' + i / 10u);
            name[2] = (char)('0' + i % 10u);
            int rc = xfsmount_unlink(name);
            if (rc != KERR_OK) {
                kprintf("fswrite:   pass %u: unlink %s failed (rc %d)\n", pass, name, rc);
                return rc;
            }
        }
    }
    return KERR_OK;
}

/* Writes until the allocator has to leave the group it started in.
 *
 * **The only way to reach that path is to fill a group**, and the fixture's
 * are the default four of eighty megabytes — raising the count to make them
 * smaller makes `mkfs` demand a log that will not fit in one. So this
 * writes twenty thousand blocks, which costs nothing against a RAM disk.
 * It stops the moment the counter moves rather than writing a fixed
 * amount, because how much it takes depends on where `mkfs` put the log.
 *
 * The bytes are checked afterwards: an allocation from a second group is
 * also a second *extent*, and a file whose extents are right in the inode
 * and wrong on disk reads back as somebody else's data. */
static int fill_past_one_group(void) {
    static uint8_t chunk[65536];
    uint64_t at = 0;
    for (uint32_t i = 0; i < sizeof chunk; i++) {
        chunk[i] = (uint8_t)(i * 7u + 3u); /* neither zeroes nor random */
    }
    int rc = xfsmount_create("gg", 0100644u);
    while (rc == KERR_OK && xfsmount_alloc_other_group() == 0 && at < 120u * 1024u * 1024u) {
        rc = xfsmount_write("gg", at, chunk, sizeof chunk);
        at += sizeof chunk;
    }
    if (rc != KERR_OK) {
        return rc;
    }
    if (xfsmount_alloc_other_group() == 0) {
        return KERR_NOSPC; /* never crossed: the test proved nothing */
    }
    kprintf("fswrite: crossed a group after %llu KiB\n", (unsigned long long)(at / 1024u));
    {
        static uint8_t got[sizeof chunk];
        rc = xfsmount_read_at("gg", at - sizeof chunk, got, sizeof got);
        for (uint32_t i = 0; rc == KERR_OK && i < sizeof got; i++) {
            if (got[i] != chunk[i]) {
                /* **Where, and what instead.** A bare `KERR_IO` here says
                 * only that a cross-group file read back wrong, and the two
                 * ways that happens — a missing extent, which reads as
                 * zeroes, and a misaddressed one, which reads as another
                 * file — want different investigations. */
                kprintf("fswrite: gg differs at %llu+%u: 0x%x not 0x%x\n",
                        (unsigned long long)(at - sizeof chunk), i, got[i], chunk[i]);
                rc = KERR_IO;
            }
        }
    }
    return rc;
}

/* The control: the same write, with the search switched off, must fail.
 *
 * **Without this the test above proves only that writing works.** The first
 * group is full by the time it runs, so an allocator confined to it has
 * nowhere to go — and if this *succeeds*, the crossing above happened for
 * some other reason and the claim is wrong. The guarantee and its control
 * belong in one run on one machine; this project has the scar for learning
 * that twice. */
static int one_group_refuses(void) {
    static uint8_t chunk[65536];
    int rc = xfsmount_create("gh", 0100644u);
    xfsmount_single_group(true);
    for (uint64_t at = 0; rc == KERR_OK && at < 4u * 1024u * 1024u; at += sizeof chunk) {
        rc = xfsmount_write("gh", at, chunk, sizeof chunk);
    }
    xfsmount_single_group(false);
    return rc == KERR_NOSPC ? KERR_OK : (rc == KERR_OK ? KERR_IO : rc);
}

/* A filesystem left as a power cut leaves it, then mounted again.
 *
 * **The kernel dirties its own log** rather than a fixture script patching
 * a byte: it logs a transaction and omits the unmount record, which is
 * exactly what a machine losing power mid-write produces. A hand-damaged
 * log proves the parser; a log this kernel wrote and failed to close proves
 * the path a real machine takes.
 *
 * What is asserted is the whole arrangement: the filesystem **mounts** (a
 * power cut must not make a disk unreadable), its log is seen to have been
 * **dirty**, it was **replayed**, it is therefore **writable** again, and
 * the file written before the cut is still there. Replay is the step that
 * turns "readable" into "as it was", and without the writable check the
 * test would pass on a kernel that only checked and mounted read-only. */
static int dirty_then_remount(void) {
    static const char text[] = "written before the power went";
    int rc = xfsmount_create("d1", 0100644u);
    rc = rc != KERR_OK ? rc : xfsmount_write("d1", 0, text, sizeof text - 1u);
    if (rc != KERR_OK) {
        return rc;
    }
    xfsmount_leave_log_dirty(true);
    rc = xfsmount_create("d2", 0100644u);
    xfsmount_leave_log_dirty(false);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfsmount_remount();
    if (rc != KERR_OK) {
        kprintf("fswrite: a dirty filesystem would not mount (rc %d)\n", rc);
        return rc;
    }
    if (!xfsmount_log_was_dirty()) {
        return KERR_IO; /* the log closed cleanly: the test proved nothing */
    }
    if (!xfsmount_log_replayed() || !xfsmount_writable()) {
        kprintf("fswrite: replayed %u, writable %u\n", xfsmount_log_replayed() ? 1u : 0u,
                xfsmount_writable() ? 1u : 0u);
        return KERR_IO;
    }
    rc = read_back("d1", text, sizeof text - 1u);
    kprintf("fswrite: after replay, /d1 reads rc %d\n", rc);
    if (rc != KERR_OK) {
        return rc;
    }
    /* And it really is writable, not merely marked so. */
    rc = xfsmount_create("d3", 0100644u);
    kprintf("fswrite: after replay, create /d3 rc %d\n", rc);
    return rc;
}

/* The control: with replay refused, the same filesystem still mounts and is
 * still read-only.
 *
 * **Without this, "replayed" would be unfalsifiable.** The read-only
 * fallback is what a kernel does when it meets a log item it cannot apply,
 * so it is a live path rather than dead history — and a test that only ever
 * saw the replay succeed could not tell a working fallback from one that
 * had rotted. */
static int refused_replay_is_read_only(void) {
    int rc;
    xfsmount_leave_log_dirty(true);
    rc = xfsmount_create("d4", 0100644u);
    xfsmount_leave_log_dirty(false);
    if (rc != KERR_OK) {
        return rc;
    }
    xfsmount_refuse_replay(true);
    rc = xfsmount_remount();
    xfsmount_refuse_replay(false);
    if (rc != KERR_OK) {
        return rc;
    }
    if (!xfsmount_log_was_dirty() || xfsmount_log_replayed() || xfsmount_writable()) {
        return KERR_IO;
    }
    return KERR_OK;
}

/* Counts what a listing reports, and notices the one it is looking for. */
struct attr_tally {
    uint32_t seen;
    bool found_colour;
};

static int tally_attr(void *self, const uint8_t *name, uint32_t namelen, uint8_t flags,
                      uint32_t valuelen) {
    struct attr_tally *t = self;
    t->seen++;
    /* `flags` is the namespace alone, so zero means `user.` whether the
     * attribute is in the inode or in a leaf block. */
    t->found_colour = t->found_colour || (namelen == 6u && name[0] == 'c' && flags == 0);
    (void)valuelen;
    return KERR_OK;
}

/* **Attributes past one leaf block.** 600 attributes of 40-byte values are
 * about 36 KiB, which no single leaf holds: setting them all succeeds only
 * if the fork becomes node format and its leaves split, so success is the
 * shape's proof. They are counted by listing, sampled across a remount,
 * and removed, after which the fork is empty again. */
#define MANY_ATTRS 600u

static void many_attr_name(char *out, uint32_t i) {
    (void)kfmt_snprintf(out, 24, "user.a-%04u", i);
}

static int count_one(void *self, const uint8_t *name, uint32_t namelen, uint8_t flags,
                     uint32_t valuelen) {
    (void)name;
    (void)namelen;
    (void)flags;
    (void)valuelen;
    (*(uint32_t *)self)++;
    return KERR_OK;
}

static uint32_t many_attrs_listed(void) {
    uint32_t n = 0;
    return xfsmount_attr_list("w_attrs", count_one, &n) == KERR_OK ? n : UINT32_MAX;
}

/* Attribute `i` reads back as its 40 bytes. */
static int many_attr_reads(uint32_t i) {
    uint8_t want[40], got[40];
    char name[24];
    uint32_t len = 0;
    int rc;
    for (uint32_t k = 0; k < sizeof want; k++) {
        want[k] = (uint8_t)(i * 7u + k);
    }
    many_attr_name(name, i);
    rc = xfsmount_attr_get("w_attrs", name, got, sizeof got, &len);
    for (uint32_t k = 0; rc == KERR_OK && k < sizeof got; k++) {
        rc = len == sizeof got && got[k] == want[k] ? KERR_OK : KERR_IO;
    }
    return rc;
}

static int many_attributes_round_trip(void) {
    uint8_t value[40];
    char name[24];
    uint32_t listed;
    int rc = xfsmount_create("w_attrs", 0100644u);
    for (uint32_t i = 0; rc == KERR_OK && i < MANY_ATTRS; i++) {
        for (uint32_t k = 0; k < sizeof value; k++) {
            value[k] = (uint8_t)(i * 7u + k);
        }
        many_attr_name(name, i);
        rc = xfsmount_attr_set("w_attrs", name, value, sizeof value);
    }
    listed = rc == KERR_OK ? many_attrs_listed() : 0;
    rc = rc != KERR_OK ? rc : xfsmount_remount();
    for (uint32_t i = 0; rc == KERR_OK && i < MANY_ATTRS; i += 37u) {
        rc = many_attr_reads(i);
    }
    for (uint32_t i = 0; rc == KERR_OK && i < MANY_ATTRS; i++) {
        many_attr_name(name, i);
        rc = xfsmount_attr_remove("w_attrs", name);
    }
    kprintf("fswrite:   /w_attrs: %u attributes set, %u listed, %u after removal (rc %d)\n",
            MANY_ATTRS, listed, rc == KERR_OK ? many_attrs_listed() : 0, rc);
    rc = rc != KERR_OK || (listed == MANY_ATTRS && many_attrs_listed() == 0) ? rc : KERR_IO;
    return rc != KERR_OK ? rc : xfsmount_unlink("w_attrs");
}

#define ATTR_FILLERS 80u /* ~2,400 bytes: past a 2048-byte inode's 1,948-byte literal area */

/* Extended attributes: set, read back, list, remove — and then **mount the
 * filesystem again** and read them once more.
 *
 * The remount is the part that matters. Everything before it would pass on
 * a kernel that kept attributes in a variable: the writer and the reader
 * are the same code and would agree with each other about anything. Only
 * re-reading the inode from the disk proves the bytes went there, and the
 * shortform fork lives in the inode's literal area, which is also the one
 * place where getting the offset wrong would quietly overwrite the file's
 * own extent list.
 *
 * Three namespaces, because XFS stores the namespace as a **flag** and the
 * name without its prefix: a test using only `user.` would pass just as
 * well on a kernel that stored the prefix as part of the name, which Linux
 * would then not find. */
static int attributes_round_trip(void) {
    static const uint8_t purple[] = {'p', 'u', 'r', 'p', 'l', 'e'};
    static const uint8_t level[] = {'9'};
    uint8_t out[32];
    uint32_t len = 0;
    struct attr_tally t = {0, false};
    uint64_t conversions = 0;
    int rc = xfsmount_create("a1", 0100644u);
    rc = rc != KERR_OK ? rc : xfsmount_attr_set("a1", "user.colour", purple, sizeof purple);
    rc = rc != KERR_OK ? rc : xfsmount_attr_set("a1", "trusted.level", level, sizeof level);
    if (rc != KERR_OK) {
        kprintf("fswrite: setting an attribute failed (rc %d)\n", rc);
        return rc;
    }
    /* A name in a namespace this kernel does not know is refused, not
     * stored as a user attribute: a name that round-trips here and means
     * something else to Linux is worse than one that was rejected. */
    if (xfsmount_attr_set("a1", "nonsense.x", level, 1u) == KERR_OK) {
        return KERR_IO;
    }
    rc = xfsmount_attr_get("a1", "user.colour", out, sizeof out, &len);
    if (rc != KERR_OK || len != sizeof purple || out[0] != 'p' || out[5] != 'e') {
        kprintf("fswrite: user.colour read back wrong (rc %d, %u bytes)\n", rc, len);
        return rc != KERR_OK ? rc : KERR_IO;
    }
    rc = xfsmount_attr_list("a1", tally_attr, &t);
    if (rc != KERR_OK || t.seen != 2u || !t.found_colour) {
        kprintf("fswrite: listing saw %u attribute(s)\n", t.seen);
        return rc != KERR_OK ? rc : KERR_IO;
    }
    /* **Across a mount.** The attributes have to be on the disk. */
    rc = xfsmount_remount();
    if (rc != KERR_OK) {
        return rc;
    }
    len = 0;
    rc = xfsmount_attr_get("a1", "trusted.level", out, sizeof out, &len);
    if (rc != KERR_OK || len != 1u || out[0] != '9') {
        kprintf("fswrite: trusted.level did not survive the mount (rc %d)\n", rc);
        return rc != KERR_OK ? rc : KERR_IO;
    }
    /* And the namespaces really are distinct: `user.level` was never set. */
    if (xfsmount_attr_get("a1", "user.level", out, sizeof out, &len) != KERR_NOENT) {
        return KERR_IO;
    }
    /* **Past what the inode holds**, so the fork has to become a leaf
     * block. Each filler costs about thirty bytes, and there are enough of
     * them to overflow the largest literal area XFS makes (1,948 bytes, a
     * 2048-byte inode): a dozen sufficed for 512-byte inodes, and stopped
     * sufficing on 1024-byte ones once those kept their whole fork. Without
     * this the leaf writer would never run — and the leaf *reader* would
     * stay unexercised too, which is how its name/value layout came to be
     * wrong in the first place. */
    for (uint32_t i = 0; rc == KERR_OK && i < ATTR_FILLERS; i++) {
        char attr[20] = "user.filler00";
        uint8_t body[16];
        attr[11] = (char)('0' + i / 10u);
        attr[12] = (char)('0' + i % 10u);
        for (uint32_t k = 0; k < sizeof body; k++) {
            body[k] = (uint8_t)('a' + i);
        }
        rc = xfsmount_attr_set("a1", attr, body, sizeof body);
    }
    conversions = xfsmount_attrs_to_leaf();
    if (rc != KERR_OK || conversions == 0) {
        kprintf("fswrite: the attribute fork did not become a leaf (rc %d, %llu)\n", rc,
                (unsigned long long)conversions);
        return rc != KERR_OK ? rc : KERR_IO;
    }
    /* Everything still there, through the leaf: the two originals and the
     * twelve fillers. And read **after a mount**, so the leaf block is read
     * from the disk rather than from the buffer that wrote it. */
    rc = xfsmount_remount();
    if (rc != KERR_OK) {
        return rc;
    }
    len = 0;
    rc = xfsmount_attr_get("a1", "user.filler07", out, sizeof out, &len);
    if (rc != KERR_OK || len != 16u || out[0] != 'h') {
        kprintf("fswrite: a leaf attribute read back wrong (rc %d, %u bytes, 0x%x)\n", rc,
                len, len > 0 ? out[0] : 0u);
        return rc != KERR_OK ? rc : KERR_IO;
    }
    t.seen = 0;
    t.found_colour = false;
    rc = xfsmount_attr_list("a1", tally_attr, &t);
    if (rc != KERR_OK || t.seen != ATTR_FILLERS + 2u || !t.found_colour) {
        kprintf("fswrite: the leaf listed %u attribute(s), wanted %u\n", t.seen, ATTR_FILLERS + 2u);
        return rc != KERR_OK ? rc : KERR_IO;
    }
    /* **A value that cannot live in a block with its name**, so it goes
     * into blocks of its own. Three kilobytes needs one on a 4 KiB
     * filesystem; the bytes are a pattern rather than a constant so that a
     * block written at the wrong offset, or two blocks swapped, is a
     * mismatch rather than a coincidence. */
    {
        static uint8_t big[3000];
        static uint8_t got[3000];
        for (uint32_t i = 0; i < sizeof big; i++) {
            big[i] = (uint8_t)(i * 31u + 7u);
        }
        rc = xfsmount_attr_set("a1", "user.blob", big, sizeof big);
        if (rc != KERR_OK) {
            kprintf("fswrite: a remote value would not be written (rc %d)\n", rc);
            return rc;
        }
        /* Across a mount, so the value's blocks are read from the disk. */
        rc = xfsmount_remount();
        rc = rc != KERR_OK ? rc
                           : xfsmount_attr_get("a1", "user.blob", got, sizeof got, &len);
        if (rc != KERR_OK || len != sizeof big) {
            kprintf("fswrite: a remote value read back %u bytes (rc %d)\n", len, rc);
            return rc != KERR_OK ? rc : KERR_IO;
        }
        for (uint32_t i = 0; i < sizeof big; i++) {
            if (got[i] != big[i]) {
                kprintf("fswrite: the remote value differs at byte %u\n", i);
                return KERR_IO;
            }
        }
        /* And a buffer too small is refused rather than half filled. */
        if (xfsmount_attr_get("a1", "user.blob", got, 16u, &len) != KERR_RANGE) {
            return KERR_IO;
        }
        kprintf("fswrite: a %u-byte value went to its own blocks and came back\n",
                (uint32_t)sizeof big);
    }
    rc = xfsmount_attr_remove("a1", "user.colour");
    rc = rc != KERR_OK ? rc
                       : (xfsmount_attr_get("a1", "user.colour", out, sizeof out, &len) ==
                                  KERR_NOENT
                              ? KERR_OK
                              : KERR_IO);
    /* Removing one must not remove the other. */
    rc = rc != KERR_OK ? rc : xfsmount_attr_get("a1", "trusted.level", out, sizeof out, &len);
    /* **The captured count, not a fresh read.** The mount below this point
     * resets the filesystem's counters, so reading them at the end reports
     * zero for work that certainly happened — which it did, and said `0 to
     * leaf` on a run where the conversion had just been asserted a few
     * lines above. Third time in this session that a re-mount wiped a
     * number that was then read: the rule is that a counter is captured
     * where it is meaningful, not where it is convenient to print. */
    kprintf("fswrite: attributes set, listed, survived a mount, removed; %llu to leaf\n",
            (unsigned long long)conversions);
    return rc;
}

/* Reproduces exactly what the writable descriptor did, against whatever
 * filesystem is mounted.
 *
 * **Written because that path corrupted a real card**: the operator's root
 * filesystem went from 8 entries to 1116 with names that are not text, and
 * the files themselves still read — so the damage is in the root
 * directory's own blocks. The descriptor layer did two things no other
 * caller does, and this does both in the same order so that a fixture image
 * can say which one is at fault:
 *
 *   1. a **zero-length create** at open, `write_at(dir, leaf, 0, NULL, 0)`;
 *   2. **chunked writes at increasing offsets**, 32 KiB at a time, which is
 *      what a Go `io.Copy` produces.
 *
 * It then lists the root and counts, because the corruption's signature is
 * the entry count rather than any one failure — every individual call
 * returned success on the card. A test that only checked return codes would
 * have passed on the run that did the damage. */
#define CHUNK_PROBE_BYTES 32768u
#define CHUNK_PROBE_CHUNKS 3u

static int32_t count_root_entries(void) {
    return xfsmount_list_root();
}

static void run_chunked_write_probe(void) {
    static uint8_t chunk[CHUNK_PROBE_BYTES];
    int32_t before, after;
    int rc;
    if (!xfsmount_writable()) {
        kprintf("chunked: this filesystem may not be written\n");
        return;
    }
    for (uint32_t i = 0; i < CHUNK_PROBE_BYTES; i++) {
        chunk[i] = (uint8_t)(i ^ 0x5au);
    }
    before = count_root_entries();
    /* The zero-length create the descriptor layer does at open. */
    rc = xfsmount_write_at("/", "chunky", 0, NULL, 0);
    kprintf("chunked: the zero-length create said rc %d\n", rc);
    for (uint32_t c = 0; c < CHUNK_PROBE_CHUNKS && rc == KERR_OK; c++) {
        rc = xfsmount_write_at("/", "chunky", (uint64_t)c * CHUNK_PROBE_BYTES, chunk,
                               CHUNK_PROBE_BYTES);
        kprintf("chunked: chunk %u at offset %u said rc %d\n", c, c * CHUNK_PROBE_BYTES, rc);
    }
    after = count_root_entries();
    /* **The count is the assertion.** Every call above can return success
     * while the directory grows by hundreds of entries, which is exactly
     * what happened on the card. */
    kprintf("chunked: the root had %d entries and now has %d\n", before, after);
    if (after != before + 1) {
        kprintf("chunked: **the directory gained %d entries for one file**\n", after - before);
    }
    (void)xfsmount_unlink_path("/chunky");
}

static void run_write_selftest(void) {
    static const char text[] = "a file this kernel wrote";
    const uint32_t len = (uint32_t)(sizeof text - 1u);
    uint64_t one = 0, two = 0;
    uint32_t links = 0;
    bool ok = true;
    if (!xfsmount_writable()) {
        kprintf("fswrite: this filesystem may not be written\n");
        return;
    }
    /* **Cleared first, so the test can be run twice.** It left `/w1` and
     * `/w2` on the card, and the second run then failed at its first step
     * with `EEXIST` — which reads as "writing is broken" when it means "it
     * worked last time". A test that only passes on a fresh disk is a test
     * that stops being runnable the moment it passes. Failures here are
     * ignored on purpose: the files are usually absent, and that is not an
     * error. */
    (void)xfsmount_unlink_path("/w2");
    (void)xfsmount_unlink_path("/w1");
    ok = ok && wrote_and_checked("create /w1", xfsmount_create("w1", 0100644u));
    ok = ok && wrote_and_checked("write /w1", xfsmount_write("w1", 0, text, len));
    ok = ok && wrote_and_checked("read /w1 back", read_back("w1", text, len));
    ok = ok && wrote_and_checked("link /w1 -> /w2", xfsmount_link("w1", "w2"));
    ok = ok && wrote_and_checked("read /w2 back", read_back("w2", text, len));
    if (ok && xfsmount_inode_of("w2", &two, &links) == KERR_OK) {
        ok = wrote_and_checked("two names, one inode", links == 2u ? KERR_OK : KERR_IO);
        (void)xfsmount_inode_of("w1", &one, &links);
        ok = ok && wrote_and_checked("the same inode", one == two ? KERR_OK : KERR_IO);
    }
    ok = ok && wrote_and_checked("rename /w2 -> /w3", xfsmount_rename("w2", "w3"));
    ok = ok && wrote_and_checked("read /w3 back", read_back("w3", text, len));
    ok = ok && wrote_and_checked("/w2 is gone",
                                 xfsmount_inode_of("w2", &two, &links) == KERR_OK ? KERR_IO
                                                                                  : KERR_OK);
    /* The link count's reason for existing: removing one name must leave
     * the file reachable under the other, with its contents intact. */
    ok = ok && wrote_and_checked("unlink /w1", xfsmount_unlink("w1"));
    ok = ok && wrote_and_checked("/w3 survives it", read_back("w3", text, len));
    ok = ok && wrote_and_checked("unlink /w3", xfsmount_unlink("w3"));
    ok = ok && wrote_and_checked("/w3 is gone",
                                 xfsmount_inode_of("w3", &two, &links) == KERR_OK ? KERR_IO
                                                                                  : KERR_OK);
    ok = ok && wrote_and_checked("grow past shortform", grow_a_directory());
    /* **Said out loud, because the alternative is a test that cannot
     * fail.** Seven hundred names need a second chunk of inodes, a block
     * directory, a leaf, a second data block under it and then a node only
     * if each boundary is actually crossed — and a run that crossed none of
     * them would print every step as passing while never touching the code
     * that does the growing.
     *
     * Printed **here** rather than at the end: the dirty-log step below
     * mounts the filesystem again, which resets the counters it would
     * otherwise be read after. The first version did read them after, and
     * reported five zeroes on a run that had done all five. */
    {
        uint64_t to_block = 0, to_leaf = 0, to_node = 0, data_blocks = 0;
        xfsmount_growth_counts(&to_block, &to_leaf, &to_node, &data_blocks);
        kprintf("fswrite: %llu inode chunk(s), %llu to block, %llu to leaf, %llu to node, "
                "%llu data block(s), %llu leaf split(s)\n",
                (unsigned long long)xfsmount_inode_chunks_added(),
                (unsigned long long)to_block, (unsigned long long)to_leaf,
                (unsigned long long)to_node, (unsigned long long)data_blocks,
                (unsigned long long)xfsmount_leaf_splits());
    }
    ok = ok && wrote_and_checked("a symlink round trips", symlink_round_trip());
    ok = ok && wrote_and_checked("a long target is refused", long_target_refused());
    ok = ok && wrote_and_checked("readlink refuses a file", readlink_refuses_a_file());
    ok = ok && wrote_and_checked("a dot component is refused", dots_are_refused());
    ok = ok && wrote_and_checked("a truncate frees its blocks", truncate_frees_blocks());
    ok = ok && wrote_and_checked("a truncate keeps the last block", truncate_rounds_up());
    ok = ok && wrote_and_checked("a grow makes a hole", truncate_grows_sparsely());
    ok = ok && wrote_and_checked("a create honours the umask", umask_is_consulted());
    ok = ok && wrote_and_checked("statfs reports real counters", statfs_is_real());
    ok = ok && wrote_and_checked("a mode is set and read back", chmod_round_trip());
    ok = ok && wrote_and_checked("chmod cannot change the file type", chmod_keeps_the_type());
    ok = ok && wrote_and_checked("an owner is set and read back", chown_round_trip());
    ok = ok && wrote_and_checked("a rename moves a name", rename_moves_a_name());
    ok = ok && wrote_and_checked("a map grows a level of nodes", tall_file_round_trips());
    ok = ok && wrote_and_checked("allocate past one group", fill_past_one_group());
    ok = ok && wrote_and_checked("one group alone must refuse", one_group_refuses());
    /* Last, because it leaves the filesystem read-only: anything after it
     * would be testing a mount that refuses writes by design. */
    /* Before the dirty-log steps, which leave the filesystem read-only in
     * the control's case and would refuse an attribute write. */
    ok = ok && wrote_and_checked("attributes round trip", attributes_round_trip());
    ok = ok && wrote_and_checked("attributes past one leaf", many_attributes_round_trip());
    ok = ok && wrote_and_checked("a dirty log is replayed", dirty_then_remount());
    ok = ok && wrote_and_checked("refused replay stays read-only",
                                 refused_replay_is_read_only());
    kprintf("fswrite: %s\n", ok ? "every step passed" : "a step FAILED");
}

/* Reads a named file and says what it found: `minikern.cat=<path>`.
 *
 * **The instrument the filesystem work needs.** Listing a directory walks
 * its data blocks; *finding* a file by name is a different operation, and on
 * anything bigger than a single-block directory it goes through the hash
 * index that leaf and node formats add. Reading the file then exercises the
 * extent map, which is where a large or fragmented file moves into a b-tree.
 * So one knob covers lookup and extent reading, which are the two halves of
 * `ROADMAP.md` §3's open gaps.
 *
 * A checksum rather than the contents: the point is whether the right bytes
 * came back, and a 5 MB file on a serial console is not an answer anybody
 * reads. Addition is enough — this is detecting a reader that returns the
 * wrong blocks, not an adversary. */
static void cat_a_file(const char *path) {
    uint8_t *bytes = NULL;
    uint32_t size = 0;
    uint64_t sum = 0;
    int rc = xfsmount_read_file(path, INIT_MAX_BYTES, &bytes, &size);
    if (rc != KERR_OK) {
        /* **The counters on the failure path too.** Which lookup path ran
         * is the first question a failure raises — the hash index and the
         * walk fail for different reasons — and printing them only on
         * success is how a failure becomes a mystery. */
        uint64_t hashed = 0, walked = 0;
        xfsmount_lookup_counts(&hashed, &walked);
        kprintf("cat: %s cannot be read (rc %d, %llu hashed, %llu walked)\n", path, rc,
                (unsigned long long)hashed, (unsigned long long)walked);
        return;
    }
    for (uint32_t i = 0; i < size; i++) {
        sum += bytes[i];
    }
    {
        uint64_t hashed = 0, walked = 0;
        xfsmount_lookup_counts(&hashed, &walked);
        /* **Says whether the index answered, as well as how often.**
         *
         * The counts alone cannot be asserted usefully. A test that demanded
         * "0 walked" was demanding something wrong: a shortform or
         * block-format directory has no leaf block to search, so walking is
         * the *correct* path for one, and the boot looks things up in small
         * directories — `/var` for the log, among others. The case failed on
         * three legitimate walks while the index was working perfectly.
         *
         * Pinning the exact numbers instead would make the case fail
         * whenever the boot's own lookups change, which is not what it is
         * about. So the kernel states the property and the test asserts
         * that: the index was consulted, or it was not. */
        kprintf("cat: hash index %s\n", hashed != 0 ? "answered" : "was never reached");
        kprintf("cat: %s is %u bytes, checksum %llu (%llu hashed, %llu walked)\n", path, size,
                (unsigned long long)sum, (unsigned long long)hashed,
                (unsigned long long)walked);
    }
    kfree(bytes);
}

/* Builds and runs a process from an ELF already in memory.
 *
 * The disk path and this one differ only in where the bytes come from, so
 * everything after the build is the same — and the reporting is the part
 * that matters, which is why it is repeated here rather than hidden behind
 * a flag on one function that then has to explain itself twice. */
static void run_program_from_memory(const uint8_t *image, uint32_t size, const char *name) {
    struct uproc *proc = uspace_alloc();
    int64_t status;
    int rc;
    if (proc == NULL) {
        kprintf("init: no free process slot\n");
        return;
    }
    rc = uspace_build_elf(proc, &(struct exec_files){.image = image, .bytes = size}, name);
    if (rc != KERR_OK) {
        kprintf("init: %s will not load (rc %d)\n", name, rc);
        uspace_release(proc);
        return;
    }
    status = uspace_run(proc);
    if (cmdline_has(boot_cmdline, "minikern.audit")) {
        uspace_audit_aliases(proc);
    }
    kprintf("init: %s exited with %lld after %llu syscalls (%llu stale-translation faults)\n",
            name, (long long)status, (unsigned long long)uspace_syscalls(),
            (unsigned long long)uspace_stale_faults());
    report_threads_if_asked();
    report_mapping_counters();
    report_hart_usage();
    uspace_destroy(proc);
}

/* The init program to run: `minikern.initpath=` when it is an absolute path
 * without `..` that fits `cap`, otherwise `/sbin/init` (`cmdline_init_path`,
 * host-tested in `cmdline_test`).
 *
 * It exists for recovery: the serial console has no shell, so an /init that
 * boots but never brings up sshd leaves the board unreachable. U-Boot's
 * bootargs can name the previous init (`minikern.initpath=/sbin/init.prev`)
 * and get it back without opening the box. A refused value says why and falls
 * back to /sbin/init rather than running nothing. */
static const char *init_path(char *buf, size_t cap) {
    bool refused = false;
    const char *path = cmdline_init_path(boot_cmdline, buf, cap, &refused);
    if (refused) {
        kprintf("init: minikern.initpath refused (empty, too long, relative or ..): using %s\n",
                CMDLINE_DEFAULT_INIT);
    }
    return path;
}

/* Runs the program at `path` as init until it exits. False only when the
 * file could not be read, which is the one failure where another path is
 * worth trying (`run_init`); a file that reads but will not load is a
 * broken init, and running an older one silently would hide that. */
static bool run_init_from_disk(const char *path) {
    struct uproc *proc = uspace_alloc();
    uint8_t *image = NULL;
    uint32_t size = 0;
    struct exec_files files;
    int64_t status;
    int rc;
    if (knet_start_alone()) { /* unless a card brought the stack up */
        (void)start_with_a_fixed_address(); /* no cable: the set address waits for Wi-Fi to carry it */
    }
    if (proc == NULL) {
        kprintf("init: no free process slot\n");
        return true;
    }
    rc = xfsmount_read_file(path, INIT_MAX_BYTES, &image, &size);
    if (rc != KERR_OK) {
        kprintf("init: cannot read %s (rc %d)\n", path, rc);
        uspace_release(proc);
        return false;
    }
    kprintf("init: %s is %u bytes\n", path, size);
    files = (struct exec_files){.image = image, .bytes = size};
    rc = syscall_read_interpreter(&files);
    rc = rc != KERR_OK ? rc : uspace_build_elf(proc, &files, path);
    /* The files are copied into the process's pages, so they are not needed
     * once the address space is built. */
    kfree(image);
    kfree((void *)files.interp);
    if (rc != KERR_OK) {
        /* Each refusal says which one it was. "Headers refused" for
         * everything made a collision while building the address space look
         * like a bad executable, which sent the search to the wrong file. */
        kprintf("init: %s will not load (rc %d: %s)\n", path, rc,
                rc == KERR_NOEXEC  ? "not a RISC-V 64 program"
                : rc == KERR_INVAL ? "the headers contradict the file"
                : rc == KERR_EXIST ? "its address space collides with the kernel's mappings"
                : rc == KERR_NOMEM ? "out of memory"
                                   : "refused");
        uspace_release(proc);
        return true;
    }
    status = uspace_run(proc);
    /* **The alias audit, on a real address space.** Asked here because a
     * clean answer from it is load-bearing for §0 — it is the reason "two
     * virtual addresses over one frame" is excluded — and an audit that
     * examines nothing gives exactly the same clean answer. Run at exit,
     * where the program's mappings are all still in place and at their most
     * numerous, it reports how many user pages it looked at, which is what
     * turns its answer into evidence. */
    if (cmdline_has(boot_cmdline, "minikern.audit")) {
        uspace_audit_aliases(proc);
    }
    kprintf("init: %s exited with %lld after %llu syscalls (%llu stale-translation faults)\n",
            path, (long long)status, (unsigned long long)uspace_syscalls(),
            (unsigned long long)uspace_stale_faults());
    /* Pages backed on first touch rather than at `mmap`. Zero would mean
     * demand paging is not happening whatever the code says — the one
     * number that tells "lazy" from "eager somewhere else". */
    report_mapping_counters();
    report_hart_usage();
    /* The stack's own counters after a program that used it. A reset or a
     * drop is the difference between "the program's logic is wrong" and
     * "the stack refused something", and they are indistinguishable from
     * the program's error message alone. */
    if (cmdline_has(boot_cmdline, "minikern.netstat")) {
        knet_report();
    }
    report_threads_if_asked();
    uspace_destroy(proc);
    return true;
}

/* Init, from where `init_path` says; and from CMDLINE_LEGACY_INIT when that
 * was the default and could not be read, so a card made before init moved to
 * /sbin still boots. A path named on the command line (returned in `buf`)
 * gets no fallback: the operator asked for that one program. */
/* Said before init runs, when every driver has registered its files: a
 * `/proc` file the full table refused takes what was installed after it
 * along (the display card went that way, unseen, for days). */
static void say_what_procfs_refused(void) {
    if (procfs_refused() != 0) {
        kprintf("procfs: **the table is full (%u files): %u refused; raise PROCFS_MAX_FILES**\n", procfs_files(),
                procfs_refused());
    }
}

static void run_init(void) {
    say_what_procfs_refused();
    char buf[128];
    const char *path = init_path(buf, sizeof buf);
    if (run_init_from_disk(path) || path == buf) {
        return;
    }
    kprintf("init: trying %s, where older cards keep it\n", CMDLINE_LEGACY_INIT);
    (void)run_init_from_disk(CMDLINE_LEGACY_INIT);
}

/* The watermark, and its control: a program that asks for nothing.
 *
 * **The pressure has to be brought to the program.** No program this kernel
 * can run will put 8 GiB of DRAM under real memory pressure, so the
 * watermark is set to the free-page count as it stands: the program's very
 * first allocation then drops free below it and the kernel starts paging
 * out. Reclaim frees frames, so free rises back above the mark and reclaim
 * stops — the equilibrium a real machine under pressure sits in, reached
 * from the other direction.
 *
 * The control is the same program with the watermark at **zero**, which is
 * what swappiness 0 means and the setting an operator actually checks for.
 * Without it, "pages went out" would not distinguish the policy working
 * from the policy ignoring its own switch. */
static void run_pressure_selftest(void) {
    uint64_t before, unasked, chances;
    uint32_t saved_swappiness;
    if (!swap_enabled()) {
        kprintf("swappress: swap is not enabled, so there is no policy to test\n");
        return;
    }
    /* The control first, while nothing has been paged out unasked yet.
     *
     * **Swappiness to zero, not the override to zero.** The override's zero
     * means "derive the watermark", so setting it expecting the policy to be
     * off gets the derived watermark — sixty thousand pages here — and a
     * control that passes because free happens to be two million. That is a
     * control proving nothing, which is worse than none: it would have
     * signed off a policy that ignored its own switch. */
    saved_swappiness = swap_swappiness();
    swap_set_swappiness(0);
    swap_set_watermark(0);
    before = uspace_pages_out_unasked();
    run_one_user_program("pressure", user_pressure_start, user_pressure_end);
    if (uspace_pages_out_unasked() != before) {
        kprintf("swappress: FAILED — pages went out with the watermark at zero\n");
        return;
    }
    kprintf("swappress: with swappiness at zero, nothing went out unasked\n");
    swap_set_swappiness(saved_swappiness);
    /* **A little above free, not at it.** The watermark is a deficit the
     * kernel works to close, so setting it exactly at the free count asks
     * for a page out on every fault for ever; a modest margin asks for a
     * bounded amount of paging and then stops, which is what a machine
     * under real pressure does. */
    {
        uint32_t free_now = mem_free_pages_count();
        kprintf("swappress: free is %u pages; setting the watermark to %u\n", free_now,
                free_now + 64u);
        swap_set_watermark(free_now + 64u);
    }
    kprintf("swappress: running the program again, under the watermark\n");
    uspace_trace_faults(10u);
    run_one_user_program("pressure", user_pressure_start, user_pressure_end);
    kprintf("swappress: the second run returned\n");
    swap_set_swappiness(0);
    swap_set_watermark(0);
    unasked = uspace_pages_out_unasked() - before;
    chances = uspace_second_chances();
    kprintf("swappress: %llu out unasked, %llu second chance(s), %llu A-bit fault(s)\n",
            (unsigned long long)unasked, (unsigned long long)chances,
            (unsigned long long)uspace_accessed_faults());
    /* Both numbers, because each alone can be satisfied by the wrong code:
     * pages going out says the watermark fired, and second chances say the
     * **clock** chose them rather than the old take-the-first-page policy,
     * which would report none. */
    kprintf("swappress: %s\n", unasked > 0 && chances > 0
                                    ? "the watermark and the clock both acted"
                                    : "FAILED");
}

static void run_user_programs(void) {
    /* **The address-space switch goes on before any program runs.**
     *
     * `minikern.noaslr` was applied *below* most of the self-tests — twenty
     * eight lines below `wait` — so every program before that point ran
     * with randomisation on however the operator asked. Making a
     * layout-sensitive failure reproducible is the only thing the option
     * exists for, and it could not do it for the tests that needed it most.
     *
     * That is the **fourth** silent no-op recorded in this tree: a textual
     * edit that matched nothing, twice; a hex value a decimal-only parser
     * read as zero; and now a switch applied after its subject. They share
     * a shape — the operator asked, the kernel agreed, and nothing
     * happened — and the only defence is to apply a switch where nothing
     * can run before it. */
    if (cmdline_has(boot_cmdline, "minikern.noaslr")) {
        uspace_set_aslr(false);
        kprintf("aslr: off, by request\n");
    }
    /* Set before anything runs, not between the programs: a trace that
     * starts half way through is worse than none, because the first half
     * looks quiet. */
    sched_set_trace(cmdline_has(boot_cmdline, "minikern.trace"));
    /* **On**, with `minikern.periodic` to put the old clock back. Keeping
     * the switch is worth one flag: it separates "this is broken" from
     * "this is broken without a tick nudging it", which is how both of the
     * timer bugs above were identified. */
    /* `minikern.isolate=<mask>` reserves harts, by index into the hart
     * table. Indices rather than ids because the ids are the firmware's and
     * start at 1 on this board, so a mask of ids would be off by one
     * against every per-hart array in the kernel. */
    sched_set_isolated(cmdline_number(boot_cmdline, "minikern.isolate", 0u));
    sched_set_dynticks(!cmdline_has(boot_cmdline, "minikern.periodic"));
    /* `minikern.calls=N` traces the first N calls. A fixed budget was
     * useless for anything that happens late — the budget was gone long
     * before a child process made its first call. */
    syscall_set_trace(cmdline_number(boot_cmdline, "minikern.calls", 0u));
    syscall_set_trace_pid(cmdline_number(boot_cmdline, "minikern.callpid", 0u));
    syscall_trace_sleeps(cmdline_has(boot_cmdline, "minikern.sleeps"));
    sys_proc_trace_exec(cmdline_has(boot_cmdline, "minikern.exectrace"));
    syscall_trace_errors(cmdline_has(boot_cmdline, "minikern.errors"));
    signal_set_delivery(!cmdline_has(boot_cmdline, "minikern.nosignals"));
    uspace_broadcast_additions(cmdline_has(boot_cmdline, "minikern.tlbsafe"));
    uspace_fence_removals_everywhere(cmdline_has(boot_cmdline, "minikern.tlbeveryone"));
    {
        size_t envlen = 0;
        const char *env = cmdline_value(boot_cmdline, "minikern.env", &envlen);
        uspace_set_extra_env(env, (uint32_t)envlen);
    }
    syscall_allow_tgkill(!cmdline_has(boot_cmdline, "minikern.nopreempt"));
    /* `minikern.keepadvice` keeps pages a program said it did not need —
     * the defect §0 came down to, kept so the test for it can fail. */
    syscall_keep_discarded_pages(cmdline_has(boot_cmdline, "minikern.keepadvice"));
    /* `minikern.allowwx` lets a mapping be writable and executable: W^X's control. */
    syscall_allow_write_and_execute(cmdline_has(boot_cmdline, "minikern.allowwx"));
    /* `minikern.protectshares`: `mprotect` makes a page still shared after
     * `fork` plainly writable again, as it did — the control for the fix. */
    uspace_set_protect_keeps_cow(!cmdline_has(boot_cmdline, "minikern.protectshares"));
    /* Puts `gettid`'s old wrong answer back, for measuring what it cost. */
    syscall_one_tid(cmdline_has(boot_cmdline, "minikern.onetid"));
    /* Keeps the kernel heap's pages out of the frame pool — a diagnostic for
     * §0's race, which leaks about 1.5 MiB. */
    mem_heap_keep_pages(cmdline_has(boot_cmdline, "minikern.heapkeep"));
    /* The filesystem's cache: on, and asked for memory before a program is refused any. */
    filecache_enable(!cmdline_has(boot_cmdline, "minikern.nofilecache"));
    timer_arm_only_for_sooner(!cmdline_has(boot_cmdline, "minikern.eagertimer"));
    pollwait_wake_everyone(cmdline_has(boot_cmdline, "minikern.wakeallpollers"));
    sched_set_deadlines(cmdline_has(boot_cmdline, "minikern.deadlines=scan") ? SCHED_DEADLINES_BY_SCAN
                                                                             : SCHED_DEADLINES_BY_HEAP);
    fastcall_enable(!cmdline_has(boot_cmdline, "minikern.nofastcalls"));
    uspace_share_file_pages(!cmdline_has(boot_cmdline, "minikern.nosharepages"));
    uspace_bss_ahead(cmdline_has(boot_cmdline, "minikern.eagerbss"));
    if (!cmdline_has(boot_cmdline, "minikern.novdso") && vdso_install() != KERR_OK) {
        kprintf("vdso: no frames for it; programs ask the kernel for the time\n");
    }
    trap_set_time_sink(vdso_note_time);
    mem_set_shrinker(shrink_the_caches);
    xfsmount_write_through(cmdline_has(boot_cmdline, "minikern.writethrough"));
    filepages_write_through(cmdline_has(boot_cmdline, "minikern.writethrough"));
    if (filepages_install() != KERR_OK) {
        kprintf("filepages: no flusher thread; files are read and written by path\n");
    }
    xfsmount_set_change_hook(filecache_forget_path);
    /* No frame is ever handed out twice: a free becomes a leak. */
    mem_never_reuse(cmdline_has(boot_cmdline, "minikern.neverreuse"));
    /* Every mapping backed at `mmap`, as it was before demand paging. */
    uspace_back_eagerly(cmdline_has(boot_cmdline, "minikern.eager"));
    /* Every thread stays on the hart it first ran on. */
    sched_pin_threads(cmdline_has(boot_cmdline, "minikern.nomigrate"));
    sched_walk_every_slot(cmdline_has(boot_cmdline, "minikern.schedscan"));
    klock_set_inner_lock_check(sched_holds_its_lock);
    sched_wake_without_the_kernel_lock(!cmdline_has(boot_cmdline, "minikern.wakeheld"));
    /* A private futex wait sleeps and wakes with no kernel lock: the default since 2026-12-29, after an hour
     * of the stress each way with no failure and no ping lost on either. `minikern.waitheld` is the control. */
    sched_wait_without_the_kernel_lock(!cmdline_has(boot_cmdline, "minikern.waitheld"));
    /* A timer tick taken in a program is served without the kernel lock: the default since 2027-01-01, after
     * an hour of the stress and four boots of the Go gate with it (a film in Firefox: 23 frames a second of 30
     * shown without it, 25 to 27 with). `minikern.tickheld` is the control; `minikern.freetick` means nothing now. */
    sched_tick_without_the_kernel_lock(!cmdline_has(boot_cmdline, "minikern.tickheld"));
    /* A pre-emption taken in a program without the kernel lock: off while it is new. */
    sched_preempt_without_the_kernel_lock(cmdline_has(boot_cmdline, "minikern.freepreempt"));
    if (!cmdline_has(boot_cmdline, "minikern.nospacelock")) { /* the default since 2027-01-01; `minikern.spacelock` means nothing now */
        uspace_space_locks(true); /* before any program runs: a lock taken with the kernel lock must be given with it */
        trap_set_fast_fault(uspace_fault_without_the_lock);
        kprintf("uspace: a lock for each address space; simple page faults take no kernel lock (minikern.spacelock)\n");
    }
    sched_every_return_in_full(cmdline_has(boot_cmdline, "minikern.fullreturn")); /* the plain return is the default since 2027-01-01 */
    sched_set_run_queues((uint32_t)cmdline_number(boot_cmdline, "minikern.runqueues", 1));
    /* `minikern.cooperative` stops the tick taking a hart from a running
     * thread: threads still switch, but only where they chose to. */
    sched_set_preemption(!cmdline_has(boot_cmdline, "minikern.cooperative"));
    /* The checks that are too expensive to leave on. */
    uspace_set_paranoid(cmdline_has(boot_cmdline, "minikern.paranoid"));
    /* The fork fix, on unless the control asks for it off. */
    uspace_set_fork_leaves(!cmdline_has(boot_cmdline, "minikern.noforkleaves"));
    uspace_set_fork_leaf_by_leaf(cmdline_has(boot_cmdline, "minikern.forkbyleaf"));
    uspace_set_transparent_huge(!cmdline_has(boot_cmdline, "minikern.nothp"));
    uspace_set_zero_ahead(!cmdline_has(boot_cmdline, "minikern.nozeroahead"));
    uspace_fill_zeroed_pool();
    uspace_set_low_mappings(cmdline_has(boot_cmdline, "minikern.lowmap"));
    uspace_install_hooks();
    start_swap_if_asked();
    /* The controlling terminal, before anything can read it. */
    {
        static const struct console_input_port port = {.read = console_input_read,
                                                       .ready = console_input_ready};
        ktty_init(&port, 1u);
        if (!tty_by_interrupt) {
            (void)timer_add_housekeeping_hook(poll_tty_from_beat);
        }
    }
    /* **One thread, one execve**: the comparison that separates "exec is
     * broken" from "exec after Go's multi-threaded fork is broken". It needs
     * a filesystem with /bin/qservice on it, which the QuokkaOS fixture
     * image has. */
    uspace_patch_entry_for_measurement(cmdline_has(boot_cmdline, "minikern.execpatch"));
    if (cmdline_has(boot_cmdline, "minikern.execone")) {
        run_one_user_program("execone", user_execone_start, user_execone_end);
    }
    if (cmdline_has(boot_cmdline, "minikern.user")) {
        run_one_user_program("hello", user_program_start, user_program_end);
        run_one_user_program("faulter", user_faulter_start, user_faulter_end);
    }
    /* Phase 1's measurement: one busy thread, no syscalls, and whatever
     * timer interrupts the model takes for it. Embedded because the board's
     * only other way to run a program is the operator's SD card. */
    if (cmdline_has(boot_cmdline, "minikern.spin")) {
        uint64_t started = timer_ns();
        snapshot_interrupts();
        run_one_user_program("spin", user_spin_start, user_spin_end);
        kprintf("spin: %llu ms of one busy thread\n",
                (unsigned long long)((timer_ns() - started) / 1000000u));
        report_interrupts_since_snapshot("spin");
        report_hart_usage();
    }
    /* Phase 2's measurement: two threads, nice +5 against nice -5, dividing
     * one hart. Run it with `minikern.smp=off` — with four harts the two
     * threads simply run and no weighting is observable, which is a property
     * of proportional share rather than a limitation of this test. */
    if (cmdline_has(boot_cmdline, "minikern.nice")) {
        run_one_user_program("nice", user_nice_start, user_nice_end);
        report_hart_usage();
    }
    /* Phase 4's measurement: a thread pinned to hart index 2. The per-hart
     * report below is the whole test — that hart does the switches and the
     * others do none. */
    if (cmdline_has(boot_cmdline, "minikern.pin")) {
        run_one_user_program("pin", user_pin_start, user_pin_end);
        report_hart_usage();
    }
    /* Phase 5's measurement: a SCHED_FIFO thread against a fair one on one
     * hart. Run with `minikern.smp=off` for the same reason as the nice
     * test — a class only shows under contention. */
    if (cmdline_has(boot_cmdline, "minikern.rt")) {
        run_one_user_program("rt", user_rt_start, user_rt_end);
        report_hart_usage();
    }
    /* Rule 25's syscall-surface suite. The exit status is a bitmask of the
     * hostile arguments the kernel **accepted**, so 0 is a pass and any
     * other value names the missing check. */
    if (cmdline_has(boot_cmdline, "minikern.hostile")) {
        run_one_user_program("hostile", user_hostile_start, user_hostile_end);
    }
    /* Roadmap §1: fork, then wait for the child. The exit status is the
     * answer — 7 means the whole path works, 101 or 102 name where it
     * stops, and a run that never finishes means the parent is blocked. */
    if (cmdline_has(boot_cmdline, "minikern.wait")) {
        run_one_user_program("wait", user_wait_start, user_wait_end);
    }
    /* Roadmap §1: process groups, and a job-control signal sent to a group
     * rather than to a process. 7 means every step worked; 111..115 name
     * which one did not. */
    if (cmdline_has(boot_cmdline, "minikern.pgrp")) {
        run_one_user_program("pgrp", user_pgrp_start, user_pgrp_end);
    }
    /* Roadmap §1: the controlling terminal. Asks its size, reads a line,
     * writes it back. 0 means the whole path worked; 121..123 name where it
     * stopped. */
    if (cmdline_has(boot_cmdline, "minikern.term")) {
        run_one_user_program("term", user_term_start, user_term_end);
    }
    /* Roadmap §1: the identity model. 0 means privilege dropped and stayed
     * dropped; 131..134 name the step that failed. */
    if (cmdline_has(boot_cmdline, "minikern.uid")) {
        run_one_user_program("uid", user_uid_start, user_uid_end);
    }
    /* Roadmap §1: a resource limit that bites. 0 means it was read
     * honestly, lowered, enforced at the fifth descriptor, and could not be
     * raised again after dropping privilege. */
    /* Capabilities and `seccomp`: 0 means every step held, 151..160 name
     * the one that did not. */
    /* **Address randomisation is on unless this says otherwise.** A fixed
     * layout is what makes a crash address mean the same thing in two runs,
     * which is the first thing anybody debugging a fault wants. */
    if (cmdline_has(boot_cmdline, "minikern.privsep")) {
        run_one_user_program("privsep", user_privsep_start, user_privsep_end);
    }
    /* Prints its stack, heap and mapping addresses. One run proves nothing;
     * the harness runs it twice and compares. */
    if (cmdline_has(boot_cmdline, "minikern.aslr")) {
        run_one_user_program("aslr", user_aslr_start, user_aslr_end);
    }
    /* Reads `/dev/virtual/kernel_logger` as a program would — from a
     * process, because a descriptor needs one. The kernel-side version of
     * this check was refused with `EBADF`, correctly: there is no table to
     * install into at boot. */
    if (cmdline_has(boot_cmdline, "minikern.klogdev")) {
        run_one_user_program("klogdev", user_klogdev_start, user_klogdev_end);
    }
    if (cmdline_has(boot_cmdline, "minikern.rlimit")) {
        run_one_user_program("rlimit", user_rlimit_start, user_rlimit_end);
    }
    /* Roadmap §2: `mremap`, and the record `munmap` used to keep. The exit
     * status is a bitmask of six checks, so **63** is a pass and a smaller
     * number names the half that works. The `mremap` line below says how
     * many pages were re-pointed rather than copied. */
    if (cmdline_has(boot_cmdline, "minikern.mremap")) {
        run_one_user_program("mremap", user_mremap_start, user_mremap_end);
        report_mapping_counters();
    }
    /* Roadmap §2: the `mmap` flags. Seven checks in a bitmask, so **127** is
     * a pass. The populated count below is the half the program cannot see:
     * `MAP_POPULATE`'s pages are backed at `mmap` and so never appear in the
     * demand count. */
    if (cmdline_has(boot_cmdline, "minikern.mapflags")) {
        run_one_user_program("mapflags", user_mapflags_start, user_mapflags_end);
        report_mapping_counters();
    }
    /* Roadmap §0: a process ending while one of its threads is mid-flight
     * on another hart. **5** means the whole sequence worked; the kernel's
     * own "waited for" line says whether it had to catch anything, which is
     * what makes the closing of the window a measurement. */
    /* Roadmap §2: huge pages. **127** is a pass, and the count of 2 MiB
     * entries below is the half the program cannot see. */
    if (cmdline_has(boot_cmdline, "minikern.huge")) {
        run_one_user_program("huge", user_huge_start, user_huge_end);
        report_mapping_counters();
    }
    /* Roadmap §2: a mapping backed by a file. **63** is a pass, and the
     * count of pages filled from a file is the half the program cannot see
     * — a file mapping is otherwise indistinguishable from an anonymous one
     * somebody wrote the same bytes into. Needs a filesystem with `/init`
     * on it, so: `minikern.disk=sd`. */
    if (cmdline_has(boot_cmdline, "minikern.filemap")) {
        run_one_user_program("filemap", user_filemap_start, user_filemap_end);
        report_mapping_counters();
    }
    /* Roadmap §1: `^Z` from the keyboard to a job. **7** is a pass, and it
     * needs the harness to type `^Z` when the program says it is ready —
     * `runtype.py` does that; a plain boot leaves this program waiting and
     * then reporting 174, which is the honest answer to a keystroke that
     * never came. */
    if (cmdline_has(boot_cmdline, "minikern.tstp")) {
        run_one_user_program("tstp", user_tstp_start, user_tstp_end);
    }
    if (cmdline_has(boot_cmdline, "minikern.endsib")) {
        run_one_user_program("endsib", user_endsib_start, user_endsib_end);
        report_await();
    }
    if (cmdline_has(boot_cmdline, "minikern.swaptest")) {
        swap_selftest();
    }
    /* Roadmap §2: a program's pages out to swap and back, through a fault.
     * **0** is a pass, and the swap counters below are what prove the pages
     * went anywhere — the program cannot tell, which is the promise. */
    if (cmdline_has(boot_cmdline, "minikern.swapout")) {
        run_one_user_program("swap", user_swap_start, user_swap_end);
        report_swap();
    }
    /* Roadmap §2: the watermark — pages out because memory is short, with
     * the control that proves the policy and not merely the mechanism. */
    if (cmdline_has(boot_cmdline, "minikern.swappress")) {
        run_pressure_selftest();
    }
    /* Roadmap §0: every register a preempted thread is entitled to keep.
     * **0** is a pass; any other value is the register that came back
     * wrong. Several copies at once, because one thread alone is never
     * preempted in favour of anything interesting. */
    /* Roadmap §0: the guarantee the corruption came from breaking.
     * **0** is a pass; 190..194 name the step. */
    /* Roadmap §0: two mappings must never be the same memory. **0** is a
     * pass; 100 + the slot names the region whose stamp went wrong. */
    if (cmdline_has(boot_cmdline, "minikern.mapchurn")) {
        run_one_user_program("mapchurn", user_mapchurn_start, user_mapchurn_end);
    }
    if (cmdline_has(boot_cmdline, "minikern.dontneed")) {
        run_one_user_program("dontneed", user_dontneed_start, user_dontneed_end);
    }
    if (cmdline_has(boot_cmdline, "minikern.regs")) {
        run_one_user_program("regs", user_regs_start, user_regs_end);
    }
    if (cmdline_has(boot_cmdline, "minikern.init")) {
        run_init();
    }
    /* Roadmap §3: the write path, on a filesystem in memory. */
    if (cmdline_has(boot_cmdline, "minikern.fswrite")) {
        run_write_selftest();
    }
    if (cmdline_has(boot_cmdline, "minikern.chunked")) {
        run_chunked_write_probe();
    }
    /* Automount's decision: a labelled volume where its label says. */
    if (cmdline_has(boot_cmdline, "minikern.volumes")) {
        run_volumes_selftest();
    }
    if (cmdline_has(boot_cmdline, "minikern.bootwrite")) {
        run_boot_selftest();
    }
    if (cmdline_has(boot_cmdline, "minikern.trimtest")) {
        run_trim_selftest();
    }
    /* `minikern.cat=<path>` — lookup and extent reading, in one answer. */
    {
        size_t len = 0;
        const char *spec = cmdline_value(boot_cmdline, "minikern.cat", &len);
        char path[128];
        size_t n = 0;
        while (spec != NULL && n + 1u < sizeof path && n < len) {
            path[n] = spec[n];
            n++;
        }
        if (spec != NULL && n > 0u) {
            path[n] = '\0';
            cat_a_file(path);
        }
    }
    /* **A program the boot loader left in memory**, which is how a test
     * program reaches the board without the card being rewritten. The ELF
     * is read straight out of DRAM: `uspace_build_elf` wants a buffer, and
     * the filesystem path differs only in how it obtains one. */
    if (loaded_bytes != 0 && cmdline_has(boot_cmdline, "minikern.runloaded")) {
        run_program_from_memory((const uint8_t *)mmu_phys_to_virt(loaded_at),
                                (uint32_t)loaded_bytes, "loaded");
    }
    /* **Any program on the card, named on the command line.**
     *
     * `/init` was the only thing that could be run from the filesystem, and
     * that made the card a fixed surface: a new test program meant a new
     * card, which only the operator can produce. The hunt in §0 needs its
     * reproducer on the **board** rather than under the emulator, and a
     * path is all that stands between the two. */
    {
        size_t len = 0;
        const char *spec = cmdline_value(boot_cmdline, "minikern.run", &len);
        char path[64];
        size_t n = 0;
        while (spec != NULL && n + 1u < sizeof path && n < len) {
            path[n] = spec[n];
            n++;
        }
        if (spec != NULL && n > 0u) {
            path[n] = '\0';
            (void)run_init_from_disk(path);
        }
    }
}

/* Swap, if the operator asked for it: `minikern.swap=<path>[:<swappiness>]`.
 *
 * **Off unless asked**, which is the operator's decision and the right
 * default: a kernel that starts paging without being told is one whose
 * memory behaviour nobody chose. The path is a file that already exists and
 * is fully allocated — `dd if=/dev/zero of=/swapfile bs=1M count=64` — and
 * the second field is how willing the kernel is to use it, 0 to 100.
 *
 * It is enabled here, after the filesystem is mounted and before any program
 * runs, because resolving the file's blocks needs the one and the other must
 * not be able to run without swap if swap was asked for. */
static void start_swap_if_asked(void) {
    size_t len = 0;
    const char *spec = cmdline_value(boot_cmdline, "minikern.swap", &len);
    char path[64];
    size_t n = 0;
    uint32_t swappiness = 60u; /* Linux's default, and a sane middle */
    int rc;
    if (spec == NULL || len == 0) {
        return;
    }
    while (n + 1u < sizeof path && n < len && spec[n] != ':') {
        path[n] = spec[n];
        n++;
    }
    path[n] = '\0';
    if (n < len && spec[n] == ':') {
        swappiness = (uint32_t)cmdline_number_in(spec + n + 1u, len - n - 1u, 60u);
    }
    rc = swap_enable(path, swappiness);
    if (rc != KERR_OK) {
        /* Said out loud, because a kernel that was asked for swap and
         * quietly has none will later be blamed for the memory pressure it
         * could not relieve. */
        kprintf("swap: cannot use %s (rc %d) — running without swap\n", path, rc);
    }
}

/* Does a page survive a round trip through the swap file?
 *
 * The one thing worth proving before anything is paged out for real: a
 * frame written to a slot and read back into a different frame must come
 * back byte for byte. It uses two frames rather than one on purpose —
 * reading a page back into the frame it came from would pass even if the
 * read did nothing at all.
 *
 * The pattern is derived from the offset, so a read that lands on the wrong
 * slot or at the wrong offset within one is caught rather than looking
 * right. */
static void swap_selftest(void) {
    phys_t out = 0, back = 0;
    uint32_t slot = 0;
    int rc;
    if (!swap_enabled()) {
        kprintf("swap: not enabled, so there is nothing to test\n");
        return;
    }
    if (mem_alloc_pages(1, 1, &out) != KERR_OK || mem_alloc_pages(1, 1, &back) != KERR_OK) {
        kprintf("swap: no memory for the test\n");
        return;
    }
    for (uint32_t i = 0; i < 4096u; i++) {
        ((volatile uint8_t *)mmu_phys_to_virt(out))[i] = (uint8_t)(i * 7u + 1u);
        ((volatile uint8_t *)mmu_phys_to_virt(back))[i] = 0xff;
    }
    rc = swap_out(out, &slot);
    if (rc != KERR_OK) {
        kprintf("swap: could not write a page out (rc %d)\n", rc);
        return;
    }
    rc = swap_in(slot, back);
    if (rc != KERR_OK) {
        kprintf("swap: could not read slot %u back (rc %d)\n", slot, rc);
        return;
    }
    for (uint32_t i = 0; i < 4096u; i++) {
        if (((volatile uint8_t *)mmu_phys_to_virt(back))[i] != (uint8_t)(i * 7u + 1u)) {
            kprintf("swap: **slot %u came back wrong at byte %u**\n", slot, i);
            return;
        }
    }
    kprintf("swap: a page went out to slot %u and came back byte for byte\n", slot);
    mem_free_pages(out, 1);
    mem_free_pages(back, 1);
}

/* What swap has actually done. Printed after a program that used it,
 * because the program cannot see any of this and that is the point: the
 * only evidence that a page went out and came back is the kernel's. */
static void report_swap(void) {
    uint32_t slots = 0, used = 0;
    uint64_t written = 0, read_back = 0, in = 0, out = 0;
    swap_report(&slots, &used, &written, &read_back);
    uspace_swap_report(&in, &out);
    kprintf("swap: %u of %u slots in use; %llu pages written, %llu read back\n", used, slots,
            (unsigned long long)written, (unsigned long long)read_back);
    kprintf("swap: %llu pages sent out by a process, %llu faulted back in\n",
            (unsigned long long)out, (unsigned long long)in);
}

/* True when the operator asked the machine to switch itself off at the end,
 * which is what makes a boot test a test rather than a timeout. */
static bool halt_requested(void) {
    return cmdline_equals(boot_cmdline, "minikern.halt", "poweroff");
}

static void kmain_after_devices(uint64_t hart, uint64_t dtb);

/* The boot, from the point where the kernel is running at its own address.
 *
 * **Everything registered before the jump is registered again here**,
 * because each of those registrations stored a *low* address: the console's
 * function pointers, the kernel lock's two entry points, and this hart's
 * trap vector. They still work while the identity map is there — which is
 * why the jump can be verified before that map is dropped — but a missed
 * one is a fault the moment it goes. Re-registering is cheaper than keeping
 * a list of pointers to relocate, and cannot go stale. */
/* What `mount(2)` mounts, by type: an overlay of two directories, or a
 * netfs export (whose transport the netfs hook owns). */
static int mount_by_type(const char *fstype, const char *source, const char *target,
                         const char *data) {
    const char *overlay = "overlay";
    uint32_t i = 0;
    while (fstype[i] != '\0' && fstype[i] == overlay[i]) {
        i++;
    }
    if (fstype[i] == '\0' && overlay[i] == '\0') {
        return overlayfs_mount(data, target);
    }
    return netfs_tcp_mount_hook(fstype, source, target);
}

/* `minikern.netfs=<ip>:<port>` mounts that netfs server's export at `/net`,
 * or at `/` with `minikern.netroot` — programs, init systems and test data
 * then come straight off the workstation (tools/netfs). */
static void mount_netfs_if_asked(void) {
    size_t len = 0;
    syscall_set_mount_hook(mount_by_type);
    const char *spec = cmdline_value(boot_cmdline, "minikern.netfs", &len);
    if (spec != NULL && len > 0u) {
        (void)netfs_tcp_mount(spec, len,
                              cmdline_has(boot_cmdline, "minikern.netroot") ? "/" : "/net",
                              poll_net_from_tick);
    }
}

static void kmain_high(uint64_t hart, uint64_t dtb) {
    struct console_port con = jh7110_sbi_console();
    struct bootinfo info = {0};
    console_attach(&con);
    trap_set_lock(klock_enter, klock_exit);
    trap_set_fast_call(fastcall_try);
    trap_set_fast_finish(fastcall_finish);
    trap_set_free_tick(free_tick_for_the_trap);
    trap_set_free_poke(free_poke_for_the_trap);
    klock_set_waiting_hook(trap_serve_lockless_while_waiting);
    /* The tag port, beside the lock itself: a port installed late is a port
     * that was not installed, and this file has paid for that twice. */
    trap_set_lock_tag(klock_tag);
    trap_init_cpu();
    kprintf("mmu: the kernel runs at %llx, its own half\n",
            (unsigned long long)(uintptr_t)&kmain_high);
    /* Read again rather than carried over: the old struct lived on the old
     * stack, and a pointer to it is exactly the kind of low address this
     * function exists to stop using. */
    read_bootinfo(dtb, &info);
    adopt_the_real_uart(dtb);
    bring_up_memory(&info);
    bring_up_interrupts(dtb, hart);
    bring_up_clocks(dtb);
    bring_up_storage(dtb);
    /* **After the interrupt controller and the storage probe, both.** The
     * root filesystem is on the card, so the card is read before the PLIC
     * exists; arming its interrupt is therefore a second step rather than
     * part of the probe. The scheduler's sleep goes in here too — before it
     * does, a wait releases the lock and `wfi`s, which is all the boot path
     * can do and all it needs. */
    irqwait_set_sleeper(sched_wait_on, sched_wake_on);
    irqwait_set_stepwise((struct irqwait_stepwise){sched_wait_begin, sched_wait_block, sched_wait_cancel});
    irqwait_set_identity(sched_current_tid); /* a live repair reads through its own object locks */
    irqwait_set_hold_counter(sched_hold);    /* an exit never ends a thread holding a lock */
    /* **`minikern.mmcpoll` keeps it polled**, so that the same build can be
     * measured both ways. Without it the only available comparison is
     * against a different binary, and "it is no slower than something else
     * I built" is not a measurement. */
    /* It was opt-in while a write through the interrupt did not complete;
     * waiting for `tran` with CMD13 after a write fixed that, and on
     * 2026-11-01 reads (15.6 MB/s at 50 MHz) and a mounted boot's log
     * writes were clean through it, so it is on by default. */
    /* On by default since 2026-11-01 (reads and a mounted boot's writes
     * clean at 50 MHz); `minikern.mmcpoll` keeps the card polled. */
    if (!cmdline_has(boot_cmdline, "minikern.mmcpoll")) {
        dwmmc_arm_only(cmdline_has(boot_cmdline, "minikern.mmcirqonly"));
        (void)dwmmc_use_interrupts_if_present(dtb);
    }
    queue_the_console_output(dtb);
    /* **The drive has its own switch**, because it is its own device: it
     * reads its interrupt from the PCIe host bridge rather than from its own
     * node, it is the attached disk on this board where the card is not, and
     * the card's write path through the interrupt is the unfinished part
     * above — none of which is a reason to leave the drive polling. */
    if (cmdline_has(boot_cmdline, "minikern.nvmeirqmeasure")) {
        struct fdt fdt;
        if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) == KERR_OK) {
            /* `=<mask>` writes the bridge's +180 first: one setting a boot,
             * since a PLIC pending bit cannot be cleared without enabling
             * the source. 57 is the bridge's line in the tree. */
            nvme_measure_intx(&fdt, (uint32_t)cmdline_number(boot_cmdline,
                                                              "minikern.nvmeirqmeasure", 0), 57u);
        }
    }
    if (cmdline_has(boot_cmdline, "minikern.nvmeirq") ||
        cmdline_has(boot_cmdline, "minikern.nvmeirqprobe")) {
        nvme_irq_probe_only(cmdline_has(boot_cmdline, "minikern.nvmeirqprobe"));
        (void)nvme_use_interrupts_if_present(dtb);
    }
    /* **The umask reader, before anything can create a file.** The
     * filesystem must not learn what a process is — `uspace` depends on it
     * for `execve` — so the composition root hands it a function. Without
     * this the field would be a setting nothing consults, which is the
     * failure this tree has recorded seven times. */
    xfsmount_set_umask_source(uspace_current_umask);
    bring_up_filesystem();
    restore_a_hibernated_kernel(dtb);
    if (cmdline_has(boot_cmdline, "minikern.autotrim")) {
        run_autotrim();
    }
    {
        /* **Did the device's interrupt ever reach the kernel?** The one
         * question that separates "the wait is wrong" from "the source,
         * the mask or the enable is wrong", and it cannot be answered from
         * outside. */
        uint64_t dispatched = 0, unclaimed = 0, woken = 0, timed_out = 0;
        dispatched = irq_count();
        unclaimed = irq_spurious();
        irqwait_counts(&woken, &timed_out);
        klog(KLOG_DEBUG, "irq: %llu dispatched, %llu unclaimed; waits %llu woken, %llu timed out\n",
             (unsigned long long)dispatched, (unsigned long long)unclaimed,
             (unsigned long long)woken, (unsigned long long)timed_out);
    }
    put_the_boot_log_on_disk();
    keep_the_repair_report_on_boot();
    /* An XFS entry point that forgot the volume lock (ROADMAP §3 L1): must be
     * 0. Read after the boot's own filesystem work; `XFSCHECK` prints it
     * again later. */
    kprintf("xfs: %llu entries made without the volume lock, %llu locks refused out of order\n",
            (unsigned long long)xfs_unlocked_entries(),
            (unsigned long long)xfs_lock_order_violations());
    /* **Rotation needs two boots to show itself**, and a RAM disk is
     * re-staged on every one — so there is no way to watch it except to
     * run the real path again. Three times, because the interesting case is
     * not "0 became 1" but a chain of moves not treading on each other. */
    if (cmdline_has(boot_cmdline, "minikern.klogrotate")) {
        put_the_boot_log_on_disk();
        put_the_boot_log_on_disk();
    }
    run_disk_benchmark();
    bring_up_gpio(dtb);
    if (cmdline_has(boot_cmdline, "minikern.gmac")) {
        probe_the_ethernet(dtb);
    }
    if (cmdline_has(boot_cmdline, "minikern.gmacup")) {
        bring_up_the_ethernet(dtb);
    }
    kmain_after_devices(hart, dtb);
}

void kmain(uint64_t hart, uint64_t dtb) {
    /* The hart id into `tp`, first thing: every per-hart array is indexed
     * through it, and the kernel lock asks who holds it. The firmware passed
     * it in `a0` because there is no register a supervisor can ask. */
    smp_set_this_hart(hart);
    /* Floating point, before anything might need to save it: `sstatus.FS`
     * gates those instructions in the kernel too, so a kernel that saves a
     * thread's floating-point state has to enable it for itself first. */
    fp_enable();
    /* The kernel lock, before anything can trap. Wiring it up later — after
     * a program had already run — left every syscall taking the "no lock
     * configured" path while the scheduler still released one, and the
     * ticket lock's counters drifted apart until the next hart waited for a
     * ticket that had been served. A port that is installed late is a port
     * that was not installed. */
    trap_set_lock(klock_enter, klock_exit);
    trap_set_fast_call(fastcall_try);
    trap_set_fast_finish(fastcall_finish);
    trap_set_free_tick(free_tick_for_the_trap);
    trap_set_free_poke(free_poke_for_the_trap);
    klock_set_waiting_hook(trap_serve_lockless_while_waiting);
    struct bootinfo info = {0};
    struct console_port con = jh7110_sbi_console();
    console_attach(&con);
    banner(hart);
    report_firmware();
    read_bootinfo(dtb, &info);
    /* Before anything can fault by accident: this hart's trap vector. It is
     * per hart, and a hart that skips it sends its first exception to
     * address zero. */
    trap_init_cpu();
    /* **The log's clock, as soon as the timer can answer.** Every line
     * before this reads `[00:00:00.000]`, which is the truth about them:
     * they happened before the kernel could tell how long it had been
     * alive. */
    klog_time_source(timer_ns);
    bring_up_translation(&info, dtb);
    /* The rest of the boot. There is no jump here any more: `start.S` put
     * the kernel at its linked address before `kmain` was called. The
     * device tree goes on **through the direct map**: it is read for the
     * whole boot, `boot_cmdline` points into it, and both are read while a
     * program's table is loaded — which has no identity alias (step C). */
    kmain_high(hart, (uint64_t)(uintptr_t)mmu_phys_to_virt(dtb));
}

/* The boot from the point where the devices are up — shared, because
 * `kmain_high` is where it is reached from and `kmain` only gets here when
 * translation never came up at all. */
/* `minikern.testdev`: devices with nothing behind them, for the tests. */
static void offer_the_test_devices(uint64_t dtb) {
    struct fdt fdt;
    int rc;
    if (!cmdline_has(boot_cmdline, "minikern.testdev")) {
        return;
    }
    rc = fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES);
    kprintf("testdev: rc %d\n", testdev_install());
    kprintf("testirq: rc %d\n", rc != KERR_OK ? rc : testirq_install(&fdt));
}

/* Uncached areas, and how such memory behaves here for who asks
 * (/proc/uncached_alias). */
static void offer_uncached_memory(uint64_t dtb) {
    struct fdt fdt;
    if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) == KERR_OK) {
        areas_find_the_cache(&fdt);
        if (cmdline_has(boot_cmdline, "minikern.testdev")) {
            testarea_set_tree(&fdt);
        }
        (void)aliastest_install(&fdt);
    }
}

/* A part of a named area as a buffer of the GPU's, shared as a descriptor
 * (`NAMEDAREA_IOC_GPU_PART`): programs may map it, and the descriptor is
 * its only holder, so closing it and every import lets the part go. */
static int32_t area_as_gpu_buffer(struct area *part) {
    struct pvr_bo *bo = NULL;
    int32_t fd;
    if (pvr_bo_over(part, PVR_BO_ALLOW_CPU_USERSPACE_ACCESS, &bo) != KERR_OK) {
        (void)area_delete(part);
        return KERR_NOMEM;
    }
    fd = pvr_prime_export(bo, O_CLOEXEC | O_RDWR);
    pvr_bo_put(bo);
    return fd;
}

/* `minikern.pvr`: the GPU's nodes. Off by default while no driver stands
 * behind them: a program that finds a card expects one. */
/* /proc/gpujobs: how long the GPU's jobs took, how many were lost, and how
 * many the firmware ended itself and why. */
static uint32_t gpujobs_text(char *out, uint32_t room) {
    uint32_t at = pvr_sched_times(out, room);
    return at < room ? at + pvr_ctx_ended_text(out + at, room - at) : at;
}

static void offer_the_gpu(uint64_t dtb) {
    struct fdt fdt;
    if (cmdline_has(boot_cmdline, "minikern.pvr")) {
        namedarea_set_gpu_export(area_as_gpu_buffer);
        vpu_node_set_gpu_export(area_as_gpu_buffer);
        kprintf("drm: rc %d\n", drmdev_install());
        if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) == KERR_OK) {
            pvr_power_core_divider((uint32_t)cmdline_number(boot_cmdline, "minikern.pvrclk", 0));
            pvr_fw_probe_flags((uint32_t)cmdline_number(boot_cmdline, "minikern.pvrcfg", 0));
            if (cmdline_has(boot_cmdline, "minikern.pvroscfg")) {
                pvr_fw_os_flags((uint32_t)cmdline_number(boot_cmdline, "minikern.pvroscfg", 0));
            }
            if (cmdline_has(boot_cmdline, "minikern.pvrcfg") || cmdline_has(boot_cmdline, "minikern.pvroscfg")) {
                kprintf("pvr: the firmware's flags from the command line: config |= 0x%x, OS config %s\n",
                        (uint32_t)cmdline_number(boot_cmdline, "minikern.pvrcfg", 0),
                        cmdline_has(boot_cmdline, "minikern.pvroscfg") ? "as given" : "the default");
            }
            kprintf("pvr: node rc %d\n", pvrdev_install(&fdt, cmdline_has(boot_cmdline, "minikern.pvrkdl")));
            if (procfs_add("/proc/gpujobs", gpujobs_text) != KERR_OK ||
                procfs_add_writer("/proc/gpujobs", pvr_sched_times_reset) != KERR_OK) {
                kprintf("pvr: /proc/gpujobs could not be registered\n");
            }
        }
    }
}

static void kmain_after_devices(uint64_t hart, uint64_t dtb) {
    booted_on = hart;
    bring_up_other_harts(dtb, hart);
    start_the_watchdog(dtb);
    offer_the_i2c_buses(dtb);
    offer_spi_and_pwm(dtb);
    offer_the_test_devices(dtb);
    offer_the_gpu(dtb);
    offer_uncached_memory(dtb);
    /* **After the harts are up**, because half of what it measures is about
     * them: how many are schedulable, and what an interrupt between two of
     * them costs. */
    if (cmdline_has(boot_cmdline, "minikern.pwmdactest")) {
        struct fdt fdt;
        if (fdt_open(&fdt, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) == KERR_OK) {
            prove_the_pwmdac(&fdt);
        }
    }
    offer_the_jack(dtb);
    kprintf("areas: /dev/area-policy and /proc/areas rc %d\n", namedarea_install());
    kprintf("ports: /dev/port-new and /proc/ports rc %d\n", ports_install());
    if (cmdline_has(boot_cmdline, "minikern.buses")) {
        report_the_buses(dtb);
    }
    if (cmdline_has(boot_cmdline, "minikern.busprobe")) {
        bring_up_the_buses(dtb);
    }
    if (cmdline_has(boot_cmdline, "minikern.usb")) {
        bring_up_usb();
    }
    /* **On by default**, unlike the probes above: the operator fitted a
     * radiator and a fan to keep iterations fast and wants to see what the
     * die is doing, so a temperature nobody asked for is still the answer to
     * the next question. It costs one register read per `/proc` open. */
    {
        /* **The epoch, before anything timestamps anything.** The board has
         * no real-time clock; the harness passes this workstation's time on
         * the command line and the monotonic counter carries it. A boot
         * without it says so, because a wrong date that looks right is how a
         * quota's grace period expires fifty years early. */
        wallclock_set_epoch(cmdline_number(boot_cmdline, "minikern.time", 0u));
        if (wallclock_is_real()) {
            kprintf("time: the epoch is %llu, from the command line\n",
                    (unsigned long long)wallclock_seconds());
        } else {
            kprintf("time: **no epoch given**; timestamps are seconds since boot\n");
        }
    }
    bring_up_proc();
    bring_up_thermal(dtb);
    bring_up_display(dtb);
    if (cmdline_has(boot_cmdline, "minikern.probe")) {
        struct fdt probe_tree;
        if (fdt_open(&probe_tree, (const void *)(uintptr_t)dtb, FDT_MAX_BYTES) == KERR_OK) {
            probe_report(&probe_tree,
                         (uint32_t)cmdline_number(boot_cmdline, "minikern.cpudiv", 0u));
        }
    }
    bring_up_network(dtb);
    boot_screen_reached(BOOTPROGRESS_NETWORK_UP);
    mount_netfs_if_asked();
    wait_for_ticks();
    run_user_programs();
    (void)selftest_run(boot_cmdline);
    /* **After everything, because that is when the range means something.**
     *
     * The first attempt put this in `report_detectors`, which runs fourteen
     * hundred lines before `bring_up_thermal` binds the sensor — so it
     * reported nothing, correctly, and looked like a broken sampler. The
     * boot's last line is the one place every reading has already been
     * taken. */
    report_the_thermal_range();
    report_the_hart_index();
    report_borrowed_table_writes();
    kprintf("minikern: boot complete\n");
    if (halt_requested()) {
        /* **The filesystems are put down first**, as a restart or a power-off
         * a program asks for puts them down: what programs wrote is at most
         * two seconds behind in memory (kernel/filepages.h), and operations
         * by path return before their checkpoint. Without this a boot that
         * ends here left its log open and its last writes unwritten. */
        uint64_t outside = 0, in_parts = 0;
        bool took = klock_enter(); /* the flusher thread may be in the filesystem on another hart */
        int rc = xfsmount_flush();
        klock_exit(took);
        xfsmount_txn_counts(&outside, &in_parts);
        kprintf("xfs: %llu blocks changed outside a transaction, %llu transactions not logged as one\n",
                (unsigned long long)outside, (unsigned long long)in_parts);
        if (rc != KERR_OK && rc != KERR_NODEV) {
            kprintf("minikern: the filesystems could not be flushed (rc %d)\n", rc);
        }
        kprintf("minikern: powering off\n");
        watchdog_stop();
        sbi_shutdown();
    }
    for (;;) {
        __asm__ volatile("wfi");
        timer_forget_the_cycles();
    }
}
