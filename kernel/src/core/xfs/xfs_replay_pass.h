/* xfs_replay_pass.h — the log replay's bookkeeping (xfs_logreplay.c), here
 * rather than in that file only so that `struct xfs_scratch` can hold one per
 * volume (xfs_internal.h). Nothing but the replay reads these fields. */
#ifndef MINIKERN_CORE_XFS_REPLAY_PASS_H
#define MINIKERN_CORE_XFS_REPLAY_PASS_H

#include <stdbool.h>
#include <stdint.h>

/* The item being assembled from its regions: up to one region per run of
 * logged chunks. */
#define ITEM_REGIONS_MAX 520u


struct xfs_replay_item {
    uint8_t *buf; /* the bytes: the volume's scratch, kept across every reset */
    uint32_t tid;
    uint32_t nregions;
    uint32_t want; /* regions the format promises; 0 until it is read */
    uint32_t used;
    bool open_region; /* the last region continues in the next operation */
    uint32_t off[ITEM_REGIONS_MAX];
    uint32_t len[ITEM_REGIONS_MAX];
};

/* What pass 1 records, by transaction, for pass 2 to consult once it knows
 * which transactions committed. */
/* The committed transactions' ids are kept as a set, open-addressed by the
 * id: 512 in a list was every transaction a log of this kernel's could hold
 * while each was checkpointed at once, and is not once a log carries seconds
 * of work (plan K6.2). The set is refused past three quarters full. */
#define COMMITTED_SLOTS 16384u
#define COMMITTED_MAX (COMMITTED_SLOTS / 4u * 3u)
#define CANCELS_MAX   1024u
#define INTENTS_MAX   256u
#define EFI_EXTENTS_MAX 16u

struct xfs_replay_cancel {
    uint32_t tid, seq;
    uint64_t blkno;
};

struct xfs_replay_intent {
    uint32_t tid, seq;
    uint16_t type;
    uint64_t id;
    uint32_t nextents;
    uint64_t start[EFI_EXTENTS_MAX];
    uint32_t len[EFI_EXTENTS_MAX];
};

struct xfs_replay_done {
    uint32_t tid;
    uint64_t id;
};

struct xfs_replay_pass {
    bool applying;
    bool in_txn;
    uint32_t txn_tid;
    uint32_t seq; /* items seen, in log order: the same count in both passes */
    uint32_t applied;
    uint32_t items_applied;
    struct xfs_replay_item it;
    uint32_t committed[COMMITTED_SLOTS]; /* an id plus one; 0: an empty slot */
    uint32_t ncommitted;
    bool committed_all_ones; /* the one id that plus one is 0 */
    struct xfs_replay_cancel cancels[CANCELS_MAX];
    uint32_t ncancels;
    struct xfs_replay_intent intents[INTENTS_MAX];
    uint32_t nintents;
    struct xfs_replay_done dones[INTENTS_MAX];
    uint32_t ndones;
};

#endif
