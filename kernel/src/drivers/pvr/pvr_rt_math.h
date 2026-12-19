/* pvr_rt_math — what a picture's size and samples come to in the registers of
 * the GPU's tiling (plan C8.3), as pvr_hwrt.c of Linux 7.3.9 reckons it. Pure. */
#ifndef MINIKERN_DRIVERS_PVR_RT_MATH_H
#define MINIKERN_DRIVERS_PVR_RT_MATH_H

#include <stdint.h>

#include "pvr_device.h"
#include "pvr_rogue_fwif.h"

/* Fills in the members that follow from the size. KERR_INVAL for a number of
 * samples that the hardware does not have. */
int pvr_rt_math(const struct pvr_device *core, uint32_t width, uint32_t height, uint32_t samples,
                struct rogue_fwif_hwrtdata_common *out);

#endif
