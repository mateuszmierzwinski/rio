/* pvr_dump — see pvr_dump.h. */
#include "drivers/pvr/pvr_dump.h"

#include <stddef.h>

/* The names are the members' of third_party/c/powervr's structures. */
#define FEATURE(name) {"feature", #name, offsetof(struct pvr_device, features.has_##name), 0}
#define VALUE(name) \
    {"feature", #name, offsetof(struct pvr_device, features.has_##name), offsetof(struct pvr_device, features.name)}
#define QUIRK(n) {"quirk", "brn" #n, offsetof(struct pvr_device, quirks.has_brn##n), 0}
#define ENHANCEMENT(n) {"enhancement", "ern" #n, offsetof(struct pvr_device, enhancements.has_ern##n), 0}

static const struct {
    const char *kind, *name;
    size_t here, value; /* where in struct pvr_device; value 0: none */
} facts[] = {
    FEATURE(axi_acelite),
    VALUE(cdm_control_stream_format),
    FEATURE(cluster_grouping),
    VALUE(common_store_size_in_dwords),
    FEATURE(compute),
    FEATURE(compute_morton_capable),
    FEATURE(compute_overlap),
    FEATURE(coreid_per_os),
    FEATURE(dynamic_dust_power),
    VALUE(ecc_rams),
    VALUE(fbcdc),
    VALUE(fbcdc_algorithm),
    VALUE(fbcdc_architecture),
    VALUE(fbc_max_default_descriptors),
    VALUE(fbc_max_large_descriptors),
    FEATURE(fb_cdc_v4),
    FEATURE(gpu_multicore_support),
    FEATURE(gpu_virtualisation),
    FEATURE(gs_rta_support),
    FEATURE(irq_per_os),
    VALUE(isp_max_tiles_in_flight),
    VALUE(isp_samples_per_pixel),
    FEATURE(isp_zls_d24_s8_packing_ogl_mode),
    VALUE(layout_mars),
    VALUE(max_partitions),
    VALUE(meta),
    VALUE(meta_coremem_size),
    FEATURE(mips),
    VALUE(num_clusters),
    VALUE(num_isp_ipp_pipes),
    VALUE(num_osids),
    VALUE(num_raster_pipes),
    FEATURE(pbe2_in_xe),
    FEATURE(pbvnc_coreid_reg),
    FEATURE(perfbus),
    FEATURE(perf_counter_batch),
    VALUE(phys_bus_width),
    FEATURE(riscv_fw_processor),
    FEATURE(roguexe),
    FEATURE(s7_top_infrastructure),
    FEATURE(simple_internal_parameter_format),
    FEATURE(simple_internal_parameter_format_v2),
    VALUE(simple_parameter_format_version),
    VALUE(slc_banks),
    VALUE(slc_cache_line_size_bits),
    FEATURE(slc_size_configurable),
    VALUE(slc_size_in_kilobytes),
    FEATURE(soc_timer),
    FEATURE(sys_bus_secure_reset),
    FEATURE(tessellation),
    FEATURE(tile_region_protection),
    VALUE(tile_size_x),
    VALUE(tile_size_y),
    FEATURE(tla),
    FEATURE(tpu_cem_datamaster_global_registers),
    FEATURE(tpu_dm_global_registers),
    FEATURE(tpu_filtering_mode_control),
    VALUE(usc_min_output_registers_per_pix),
    FEATURE(vdm_drawindirect),
    FEATURE(vdm_object_level_lls),
    VALUE(virtual_address_space_bits),
    FEATURE(watchdog_timer),
    FEATURE(workgroup_protection),
    VALUE(xe_architecture),
    FEATURE(xe_memory_hierarchy),
    FEATURE(xe_tpu2),
    VALUE(xpu_max_regbanks_addr_width),
    VALUE(xpu_max_slaves),
    VALUE(xpu_register_broadcast),
    FEATURE(xt_top_infrastructure),
    FEATURE(zls_subtile),
    QUIRK(44079),
    QUIRK(47217),
    QUIRK(48492),
    QUIRK(48545),
    QUIRK(49927),
    QUIRK(50767),
    QUIRK(51764),
    QUIRK(62269),
    QUIRK(63142),
    QUIRK(63553),
    QUIRK(66011),
    QUIRK(71242),
    ENHANCEMENT(35421),
    ENHANCEMENT(38020),
    ENHANCEMENT(38748),
    ENHANCEMENT(42064),
    ENHANCEMENT(42290),
    ENHANCEMENT(42606),
    ENHANCEMENT(47025),
    ENHANCEMENT(57596),
};

bool pvr_dump_fact(const struct pvr_device *core, uint32_t n, struct pvr_fact *out) {
    const uint8_t *base = (const uint8_t *)core;
    if (n >= sizeof facts / sizeof facts[0]) {
        return false;
    }
    *out = (struct pvr_fact){.kind = facts[n].kind,
                             .name = facts[n].name,
                             .here = *(const bool *)(base + facts[n].here),
                             .counts = facts[n].value != 0,
                             .value = facts[n].value != 0 ? *(const u64 *)(base + facts[n].value) : 0};
    return true;
}
