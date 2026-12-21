#include "device_pcm.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

/* The kernel's numbers and shapes (kernel/src/kernel/pcmdev.h). */
#define PCM_SETUP 0x40107001u
#define PCM_START 0x00007002u
#define PCM_STOP 0x00007003u
#define PCM_STATUS 0x80187004u

struct pcm_setup {
    uint32_t rate, period_frames, periods, frame_bytes;
};

struct pcm_status {
    uint64_t periods_played;
    uint32_t offset_bytes, state;
    uint64_t interrupts;
};

struct pcm_ctx {
    struct pcm *p;
    uint32_t period_frames, periods;
};

static struct pcm_ctx ctx; /* one device a process, as the kernel allows one holder */

static int16_t *pcm_period(void *self, uint64_t index) {
    const struct pcm_ctx *c = self;
    return c->p->ring + (size_t)(index % c->periods) * c->period_frames * 2u;
}

static int pcm_start(void *self) {
    return ioctl(((struct pcm_ctx *)self)->p->fd, PCM_START, 0);
}

static int64_t pcm_wait(void *self) {
    uint64_t played = 0;
    if (read(((struct pcm_ctx *)self)->p->fd, &played, sizeof played) != (ssize_t)sizeof played) {
        return -1;
    }
    return (int64_t)played;
}

static void pcm_stop(void *self) {
    struct pcm *p = ((struct pcm_ctx *)self)->p;
    struct pcm_status st;
    if (ioctl(p->fd, PCM_STATUS, &st) == 0) {
        p->interrupts = st.interrupts;
    }
    (void)ioctl(p->fd, PCM_STOP, 0);
}

static int set_up(struct pcm *p, uint32_t rate, uint32_t period_frames, uint32_t periods) {
    struct pcm_setup s = {.rate = rate, .period_frames = period_frames, .periods = periods};
    void *ring;
    if (ioctl(p->fd, PCM_SETUP, &s) != 0) {
        return -1;
    }
    p->ring_bytes = (size_t)periods * period_frames * s.frame_bytes;
    ring = mmap(NULL, p->ring_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, p->fd, 0);
    if (ring == MAP_FAILED) {
        return -1;
    }
    p->ring = ring;
    return 0;
}

int device_pcm_open(struct pcm *p, struct soundd_device *out, const char *path, uint32_t rate, uint32_t period_frames,
                    uint32_t periods) {
    *p = (struct pcm){.fd = open(path, O_RDWR | O_CLOEXEC)};
    if (p->fd < 0 || set_up(p, rate, period_frames, periods) != 0) {
        int saved = errno;
        device_pcm_close(p);
        errno = saved;
        return -1;
    }
    ctx = (struct pcm_ctx){.p = p, .period_frames = period_frames, .periods = periods};
    *out = (struct soundd_device){.self = &ctx, .rate = rate, .period_frames = period_frames, .periods = periods,
                                  .period = pcm_period, .start = pcm_start, .wait = pcm_wait, .stop = pcm_stop};
    return 0;
}

void device_pcm_close(struct pcm *p) {
    if (p->ring != NULL) {
        munmap(p->ring, p->ring_bytes);
    }
    if (p->fd >= 0) {
        close(p->fd);
    }
    p->ring = NULL;
    p->fd = -1;
}
