/* hibernate — memory and every program's state to a file, and the machine
 * off (plan S1.4, docs/power/hibernate-plan.md §2.2).
 *
 *   0. the board asked (`may_hibernate`): only NVMe, no USB or SD in use;
 *   1. programs frozen (`sched_freeze_all`), refused when one will not stop;
 *      the GPU then quiet: off, or asleep under its clients (S1.9);
 *   2. every volume synced: log checkpointed, unmount record written, so a
 *      boot that does not restore loses nothing;
 *   3. memory reserved for the copy: as many frames as are in use, in runs,
 *      kept out of the image by an exclusion map; refused, with the numbers,
 *      when there is not enough;
 *   4. the snapshot, on one hart with interrupts off: the context saved
 *      (`hib_save_context`), then every used frame above the firmware copied
 *      in order — the frame table comes out ascending;
 *   5. the image written through the file's own blocks (`xfsmount_map_file`):
 *      the pages, chunk by chunk, compressed (S2), then the frame and chunk
 *      tables, then the header, then a flush;
 *   6. what follows: in `HIB_AFTER_TEST`, everything let go and the machine
 *      goes on (the image stays, for `hibimg`); otherwise off, or a reboot.
 *
 * A restored kernel returns from step 4 told so, and gives back the same
 * memory (S1.5). The format is core/hibimage.h. */
#ifndef MINIKERN_KERNEL_HIBERNATE_H
#define MINIKERN_KERNEL_HIBERNATE_H

#include <stdbool.h>
#include <stdint.h>

enum hib_after {
    HIB_AFTER_TEST,     /* write, then carry on */
    HIB_AFTER_SHUTDOWN, /* write, then off */
    HIB_AFTER_REBOOT,   /* write, then a reboot that restores */
};

/* What hibernating needs from the board: the composition root's. */
struct hibernate_ports {
    void (*quiet_devices)(void); /* before the snapshot: nothing may write memory */
    void (*wake_devices)(void);  /* after, when the machine goes on */
    void (*power_off)(void);
    void (*reboot)(void);
    uint32_t (*boot_hart_index)(void); /* where the snapshot is taken: others park */
    void (*restart_harts)(uint64_t indices); /* parked harts, started as at boot */
    /* First thing in a restored kernel, with interrupts off and `stvec` still
     * the landing: the trap vector, the clock (`snapshot_ns`), this hart's
     * timer and interrupt controller, put back. */
    void (*resumed)(uint64_t snapshot_ns);
    /* Later in a restored kernel, interrupts on, before programs thaw: every
     * device the reboot reset, started again over its own memory (S1.6). */
    void (*restart_devices)(void);
    /* With programs frozen, before anything is written: the GPU off, or
     * asleep when programs have it open (S1.9); KERR_BUSY when its jobs do
     * not end, which refuses the hibernation. */
    int (*release_gpu)(void);
    /* Asked first, before anything is frozen: KERR_OK, or a refusal and why
     * (Matt, S1.6: only NVMe hibernates; not while USB or an SD card is in
     * use, which a restored kernel does not start again). */
    int (*may_hibernate)(const char **why);
    /* Every page the caches can give back is given back, after the volumes were
     * synced (so all of them are clean) and before the memory in use is counted:
     * what is only a copy of the disk is not written into the image, and does not
     * have to find its own size free beside it. NULL: nothing is given up. Without
     * it a hibernation after 4 GiB of file writes was refused "not enough free
     * memory for the copy" (2027-01-01: the page cache came four days after this
     * file). */
    void (*give_up_the_caches)(void);
};

void hibernate_set_ports(const struct hibernate_ports *ports);

/* `minikern.hibraw`: every chunk stored raw (the control for compression's
 * size and time); compressed by default (plan S2.3). */
void hibernate_store_raw(bool raw);

/* Hibernates to the file at `path`, which must be fully allocated. Runs in a
 * thread that may sleep. Answers KERR_OK when the image was written and the
 * machine goes on (`HIB_AFTER_TEST`) or was restored; an error, with
 * everything let go, when it was refused. */
int hibernate(const char *path, enum hib_after after);

/* The running kernel's build id: SHA-256 of its text and read-only data,
 * which an image must carry to be restored by it. */
void hibernate_build_id(uint8_t out[32]);

/* `/proc/hibernate`: how the last attempt went. */
uint32_t hibernate_file(char *out, uint32_t room);

#endif
