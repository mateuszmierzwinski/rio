/* See pvr_device.h. */
#include "pvr_device.h"

bool pvr_device_has_uapi_quirk(struct pvr_device *dev, u32 quirk) {
    switch (quirk) {
    case 47217:
        return dev->quirks.has_brn47217;
    case 48545:
        return dev->quirks.has_brn48545;
    case 49927:
        return dev->quirks.has_brn49927;
    case 51764:
        return dev->quirks.has_brn51764;
    case 62269:
        return dev->quirks.has_brn62269;
    default:
        return false;
    }
}

/* Follows from others: not in the firmware's description. */
static bool derived(const struct pvr_device_features *f, u32 feature) {
    switch (feature) {
    case PVR_FEATURE_CDM_USER_MODE_QUEUE:
        return f->has_cdm_control_stream_format && f->cdm_control_stream_format >= 2 &&
               f->cdm_control_stream_format <= 4;
    case PVR_FEATURE_REQUIRES_FB_CDC_ZLS_SETUP:
        return f->has_fbcdc_algorithm && (f->fbcdc_algorithm < 3 || f->has_fb_cdc_v4);
    default:
        return false;
    }
}

bool pvr_device_has_feature(struct pvr_device *dev, u32 feature) {
    const struct pvr_device_features *f = &dev->features;
    switch (feature) {
    case PVR_FEATURE_CLUSTER_GROUPING:
        return f->has_cluster_grouping;
    case PVR_FEATURE_COMPUTE_MORTON_CAPABLE:
        return f->has_compute_morton_capable;
    case PVR_FEATURE_FB_CDC_V4:
        return f->has_fb_cdc_v4;
    case PVR_FEATURE_GPU_MULTICORE_SUPPORT:
        return f->has_gpu_multicore_support;
    case PVR_FEATURE_ISP_ZLS_D24_S8_PACKING_OGL_MODE:
        return f->has_isp_zls_d24_s8_packing_ogl_mode;
    case PVR_FEATURE_S7_TOP_INFRASTRUCTURE:
        return f->has_s7_top_infrastructure;
    case PVR_FEATURE_TESSELLATION:
        return f->has_tessellation;
    case PVR_FEATURE_TPU_DM_GLOBAL_REGISTERS:
        return f->has_tpu_dm_global_registers;
    case PVR_FEATURE_VDM_DRAWINDIRECT:
        return f->has_vdm_drawindirect;
    case PVR_FEATURE_VDM_OBJECT_LEVEL_LLS:
        return f->has_vdm_object_level_lls;
    case PVR_FEATURE_ZLS_SUBTILE:
        return f->has_zls_subtile;
    default:
        return derived(f, feature);
    }
}
