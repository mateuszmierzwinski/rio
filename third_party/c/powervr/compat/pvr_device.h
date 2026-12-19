/* The part of Linux's struct pvr_device that pvr_device_info.c fills in: what
 * this core has and needs, as the firmware image says. */
#ifndef RIO_COMPAT_PVR_DEVICE_H
#define RIO_COMPAT_PVR_DEVICE_H

#include "linux/kernel.h"
#include "linux/types.h"
#include "pvr_device_info.h"

#ifndef EINVAL
#define EINVAL 22
#endif

struct pvr_device {
    u32 unknown; /* warnings about bits that this version has no name for */
    struct pvr_device_features features;
    struct pvr_device_quirks quirks;
    struct pvr_device_enhancements enhancements;
};

#define from_pvr_device(dev) (dev)
#define drm_warn(dev, what) ((void)(what), (void)(dev)->unknown++)

#endif
