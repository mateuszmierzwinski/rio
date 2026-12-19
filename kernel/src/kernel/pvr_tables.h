/* pvr_tables — pages for the GPU's page tables (plan C3.1): handed out from
 * areas of 64, past the caches, as an area for each would fill the registry
 * of named things. */
#ifndef MINIKERN_KERNEL_PVR_TABLES_H
#define MINIKERN_KERNEL_PVR_TABLES_H

#include "drivers/pvr/pvr_mmu.h"

const struct pvr_mmu_ports *pvr_tables(void);

#endif
