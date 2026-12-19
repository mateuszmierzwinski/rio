/* The part of Linux's struct pvr_device that the files beside this directory
 * use: what this core has and needs, as the firmware image says, and what
 * follows from it for the streams that programs send. */
#ifndef RIO_COMPAT_PVR_DEVICE_H
#define RIO_COMPAT_PVR_DEVICE_H

#include "linux/kernel.h"
#include "linux/types.h"
#include "pvr_device_info.h"
#include "pvr_rogue_fwif_stream.h"
#include "pvr_stream.h"

#ifndef EINVAL
#define EINVAL 22
#endif

struct pvr_device {
    u32 unknown; /* warnings about bits that this version has no name for */
    struct pvr_device_features features;
    struct pvr_device_quirks quirks;
    struct pvr_device_enhancements enhancements;
    u32 stream_musthave_quirks[PVR_STREAM_TYPE_MAX][PVR_STREAM_EXTHDR_TYPE_MAX];
};

#define from_pvr_device(dev) (dev)
#define drm_warn(dev, what) ((void)(what), (void)(dev)->unknown++)

/* One of the PVR_FEATURE_* that a stream's layout depends on. */
bool pvr_device_has_feature(struct pvr_device *dev, u32 feature);

/* A quirk that a program may be told of, by its number. */
bool pvr_device_has_uapi_quirk(struct pvr_device *dev, u32 quirk);

#endif
