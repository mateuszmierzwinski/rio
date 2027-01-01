#include "kernel/kcost.h"

#include "core/xfs/xfs.h"
#include "lib/kfmt.h"

uint64_t kcost_cycles[KCOST_COUNT], kcost_times[KCOST_COUNT];

static const char *const kcost_name[KCOST_COUNT] = {
    "open_for_writing.may_write", "open_for_writing.forget_cached", "open_for_writing.create", "open_for_writing.truncate",
    "open_for_writing.mode", "open_for_writing.pages", "unlink.tell_cache", "unlink.about_to_change", "unlink.enter_volume",
    "unlink.lookup_parent", "unlink.xfs_unlink", "unlink.settle", "unlink.leave_volume", "log.pack",
    "log.seal", "write_leaf.xfs", "log.store", "txn.seal", "txn.log", "txn.let_go", "checkpoint.log",
    "txn.operation", "other_steps", "file_write_steps"};

uint32_t kcost_file(char *out, uint32_t room) {
    uint32_t at = 0;
    for (uint32_t i = 0; i < KCOST_COUNT && at + 80u < room; i++) {
        if (kcost_times[i] != 0u) {
            at += (uint32_t)kfmt_snprintf(out + at, room - at, "%s %llu %llu\n", kcost_name[i], (unsigned long long)kcost_times[i],
                                          (unsigned long long)(kcost_cycles[i] / kcost_times[i]));
        }
    }
    {
        uint64_t commits = 0, blocks = 0;
        xfs_txn_sizes(&commits, &blocks);
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "transactions %llu blocks_in_them %llu\n", (unsigned long long)commits,
                                      (unsigned long long)blocks);
    }
    return at;
}

int32_t kcost_write(const char *text, uint32_t n) {
    (void)text;
    for (uint32_t i = 0; i < KCOST_COUNT; i++) {
        kcost_cycles[i] = kcost_times[i] = 0;
    }
    return (int32_t)n;
}
