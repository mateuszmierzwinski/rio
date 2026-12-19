/* taskpath — the paths under /proc that name a process's threads (plan K1.4):
 *
 *   /proc/<pid>/task               its threads, a directory
 *   /proc/<pid>/task/<tid>         one of them, a directory
 *   /proc/<pid>/task/<tid>/comm    its name, a file that can be written
 *   /proc/<pid>/comm               the first thread's, the process's name
 *
 * <pid> is a number or "self". musl's and glibc's pthread_setname_np write
 * the third for a thread other than the caller. Pure, host-tested
 * (taskpath_test): whether such a process or thread exists is not asked. */
#ifndef MINIKERN_CORE_TASKPATH_H
#define MINIKERN_CORE_TASKPATH_H

#include <stdint.h>

enum task_part { TASK_NONE = 0, TASK_LIST, TASK_THREAD, TASK_COMM };

struct task_path {
    enum task_part part; /* TASK_NONE: not one of these paths */
    uint32_t pid;        /* 0 for "self" */
    uint32_t tid;        /* 0 for the first thread, and for TASK_LIST */
};

/* What `path` names. A number has no sign and no leading zero, as in every
 * other name under /proc, and 0 is not an id. */
struct task_path taskpath_parse(const char *path);

#endif
