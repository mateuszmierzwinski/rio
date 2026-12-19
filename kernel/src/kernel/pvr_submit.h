/* pvr_submit — DRM_IOCTL_PVR_SUBMIT_JOBS (plan C8.4): what programs send, made
 * into jobs (pvr_sched.h), with what each waits for and signals. All the jobs
 * of one request are taken, or none. The answers are those of Linux 7.3.9
 * (pvr_job.c, pvr_sync.c: GPL-2.0-only OR MIT; read for what they do). */
#ifndef MINIKERN_KERNEL_PVR_SUBMIT_H
#define MINIKERN_KERNEL_PVR_SUBMIT_H

#include <stdint.h>

#include "kernel/drmdev.h"

const struct drm_request *pvr_submit_request(uint32_t nr);

#endif
