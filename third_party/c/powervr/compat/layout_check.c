/* Compiles every imported header, whose own assertions then check the size
 * and the offsets of each structure that the firmware reads, for whatever
 * machine this is built for. */
#include "pvr_device_info.h"
#include "pvr_fw_info.h"
#include "pvr_rogue_cr_defs.h"
#include "pvr_rogue_cr_defs_client.h"
#include "pvr_rogue_defs.h"
#include "pvr_rogue_fwif.h"
#include "pvr_rogue_fwif_client.h"
#include "pvr_rogue_fwif_common.h"
#include "pvr_rogue_fwif_dev_info.h"
#include "pvr_rogue_fwif_resetframework.h"
#include "pvr_rogue_fwif_sf.h"
#include "pvr_rogue_fwif_shared.h"
#include "pvr_rogue_fwif_stream.h"
#include "pvr_rogue_heap_config.h"
#include "pvr_rogue_mips.h"
#include "pvr_rogue_mmu_defs.h"
