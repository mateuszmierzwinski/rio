#include "kernel/kcost.h"

#include "core/xfs/xfs.h"
/* kernel/xfsmount.h's, named here: that library is built on this one. */
void xfsmount_log_chunks(uint64_t *logged, uint64_t *spared);
uint64_t xfsmount_operations_waited(void);
void xfsmount_lately_counts(uint64_t *from_memory, uint64_t *walked);
void xfsmount_name_counts(uint64_t *found, uint64_t *searched);
#include "lib/kfmt.h"

uint64_t kcost_cycles[KCOST_COUNT], kcost_times[KCOST_COUNT];

static const char *const kcost_name[KCOST_COUNT] = {
    "open_for_writing.may_write", "open_for_writing.forget_cached", "open_for_writing.create", "open_for_writing.truncate",
    "open_for_writing.mode", "open_for_writing.pages", "unlink.tell_cache", "unlink.about_to_change", "unlink.enter_volume",
    "unlink.lookup_parent", "unlink.xfs_unlink", "unlink.settle", "unlink.leave_volume", "log.pack",
    "log.seal", "write_leaf.xfs", "log.store", "txn.seal", "txn.log", "txn.let_go", "checkpoint.log",
    "txn.operation", "other_steps", "file_write_steps", "unlinkat.path", "unlinkat.kind", "unlinkat.permission",
    "unlink.writers_of", "openat.reopened_descriptor", "openat.path", "openat.open_path_mode", "openat.after",
    "openat.plain", "close",
    "call.files_given_back", "release.pages", "release.forget_cached",
    "fault.without_the_lock", "fault.file_page", "fault.with_the_lock",
    "pread", "pread.pages", "pread.ready", "pread.cache", "pread.out",
    "openat", "openat.after_the_open", "unlinkat", "unlinkat.fdobjects_unlink",
    "stat.path", "stat.identity", "stat.procfs_has", "stat.whole", "stat.number", "stat.put"};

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
        xfsmount_log_chunks(&commits, &blocks);
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "chunks_logged %llu chunks_spared %llu\n", (unsigned long long)commits,
                                      (unsigned long long)blocks);
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "operations_that_waited_for_the_log %llu\n",
                                      (unsigned long long)xfsmount_operations_waited());
        xfsmount_lately_counts(&commits, &blocks);
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "lookups_from_memory %llu lookups_walked %llu\n", (unsigned long long)commits,
                                      (unsigned long long)blocks);
        xfsmount_name_counts(&commits, &blocks);
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "names_found %llu names_searched %llu\n", (unsigned long long)commits,
                                      (unsigned long long)blocks);
    }
    return at;
}

uint8_t kcost_on;

int32_t kcost_write(const char *text, uint32_t n) {
    for (uint32_t i = 0; i < KCOST_COUNT; i++) {
        kcost_cycles[i] = kcost_times[i] = 0;
    }
    kcost_on = n >= 2u && text[0] == 'o' && text[1] == 'f' ? 0u : 1u; /* "off" stops; anything else counts from zero */
    return (int32_t)n;
}
