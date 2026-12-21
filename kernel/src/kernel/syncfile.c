#include "kernel/syncfile.h"

#include <stddef.h>

#include "core/errno.h"
#include "kernel/file.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"

#define SYNC_IOC_FILE_INFO 0xc0383e04u
#define SYNC_NAME "rio-display"

/* sync_file_info (linux/sync_file.h, MIT): no fence list is given. */
struct sync_file_info {
    char name[32];
    int32_t status;
    uint32_t flags, num_fences, pad;
    uint64_t sync_fence_info;
};

static uint32_t syncfile_poll(struct file *f) {
    return sync_fence_signalled(f->priv) ? EPOLLIN : 0u;
}

static void syncfile_release(struct file *f) {
    sync_fence_put(f->priv);
}

static int32_t file_info(struct file *f, virt_t arg) {
    struct sync_file_info info = {.status = sync_fence_signalled(f->priv) ? 1 : 0};
    for (uint32_t i = 0; SYNC_NAME[i] != '\0'; i++) {
        info.name[i] = SYNC_NAME[i];
    }
    return uspace_copy_out(arg, &info, sizeof info) == KERR_OK ? KERR_OK : KERR_FAULT;
}

static int32_t syncfile_ioctl(struct file *f, uint32_t request, virt_t arg) {
    return request == SYNC_IOC_FILE_INFO ? file_info(f, arg) : KERR_NOTTY;
}

static const struct file_ops syncfile_ops = {
    .kind = "sync_file:",
    .poll = syncfile_poll,
    .release = syncfile_release,
    .ioctl = syncfile_ioctl,
};

int syncfile_new(struct sync_fence *f) {
    struct file *file = file_new(&syncfile_ops, f, O_RDWR);
    int fd;
    if (file == NULL) {
        return KERR_NOMEM;
    }
    (void)sync_fence_get(f);
    fd = fd_install(file); /* the file is its, also when it fails */
    if (fd >= 0) {
        fd_set_cloexec(fd, true);
    }
    return fd;
}

struct sync_fence *syncfile_fence_of(int32_t fd, int32_t *why) {
    const struct file *f = fd_use(fd);
    if (f == NULL || f->ops != &syncfile_ops) {
        *why = f == NULL ? KERR_BADF : KERR_INVAL;
        return NULL;
    }
    return sync_fence_get(f->priv);
}

void syncfile_wake_all(void) {
    file_readiness_changed(NULL);
    (void)sched_futex_wake(SCHED_POLLER_KEY, 64u);
}
