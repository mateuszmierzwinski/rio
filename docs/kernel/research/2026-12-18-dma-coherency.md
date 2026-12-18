# Non-coherent DMA and uncached memory on StarFive JH7110: how Linux does it

> Research notes gathered 2026-12-18 by a research agent from live sources (a path or URL beside every
> fact), for plan row K2.2. The uncached alias is a reading of the TRM and the U74 manual; it is to be
> **measured on the board** before the areas design relies on it (K2.3). Summary: `docs/kernel/areas.md`.

Research for minikern "areas" with a cached/uncached attribute. Checked live on 2026-12-18.

**Sources used**
- **Mainline:** torvalds/linux.git at the tip on git.kernel.org. The top-level Makefile reads `VERSION = 7 / PATCHLEVEL = 4 / EXTRAVERSION = -rc7`. Raw files came from `https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/plain/<path>`. The browsable form is `.../linux.git/tree/<path>`. Abbreviation used below: **ML** = `https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/`.
- **Downstream:** github.com/starfive-tech/linux, branches `JH7110_VisionFive2_6.6.y_devel`, `JH7110_VisionFive2_6.12.y_devel` and `JH7110_VisionFive2_devel` (5.15). Abbreviation used below: **DS(branch)** = `https://github.com/starfive-tech/linux/blob/<branch>/`.
- **lore.kernel.org:** it refused automated access (Anubis bot check, then HTTP 403). Mailing-list facts were therefore taken from mirrors: lists.infradead.org pipermail, lkml.iu.edu / lkml.indiana.edu and patchew.org. The URLs are given inline.

---

## TL;DR

1. **Mainline treats every JH7110 device as DMA-coherent.**
   - No node in `jh7110.dtsi` has `dma-noncoherent`.
   - RISC-V selects `ARCH_DMA_DEFAULT_COHERENT`.
   - The only non-coherent machinery is the generic RISC-V `arch_sync_dma_*` path. On SoCs without Zicbom it can be routed to the SiFive ccache "Flush64" register (`riscv_noncoherent_register_cache_ops`). JH7110 gained that hook in May 2026 (`starfive,jh7110-ccache` + `QUIRK_NONSTANDARD_CACHE_OPS`). All three ops (wback, inv, wback_inv) are the same function, `ccache_flush_range`, which writes back and invalidates. **Invalidate is implemented as flush.**
2. **An uncached DRAM alias exists.** It is "DDR for system port" at **0x4_4000_0000–0x6_3FFF_FFFF**, which is DRAM 0x0_4000_0000 + **0x4_0000_0000** (JH7110 TRM, System Memory Map).
   - Mainline does **not** use it. Two RFC/patch series to exploit it are not merged in mainline or linux-next as of today: Bo Gan's "XPbmtUC" and Samuel Holland's "physical memory aliases".
   - StarFive's 5.15 downstream kernel used it through an `uncached-offset = <0x4 0x0>` property and `arch_dma_set_uncached()`.
   - The 6.6 and 6.12 downstream kernels dropped that property.
3. **`dma_alloc_coherent` in mainline on JH7110:**
   - Because devices are coherent, it returns plain cached linear-map memory (`page_address`), with no remap.
   - If a device *were* marked `dma-noncoherent`, the remap path would use `pgprot_dmacoherent` = `pgprot_writecombine`. Without Svpbmt or XTheadMae, `_PAGE_NOCACHE` patches to **0**, so that mapping is still **cached**. Mainline cannot produce truly uncached memory on JH7110.
4. **The mainline PowerVR driver** (`drivers/gpu/drm/imagination`) uses `drm_gem_shmem`. It sets `map_wc = !coherent` and does `dma_sync_sgtable_*` on CPU-cached BOs. Its MMU page-table pages are vmapped with `pgprot_writecombine` when non-coherent and synced with `dma_sync_single_for_device`. Mainline has no JH7110 GPU node and no JH7110 compatible. The downstream driver (img-rogue `sf_7110`) runs the GPU in "SNOOP_EMULATED" mode and does all cache maintenance with `sifive_l2_flush64_range` (Flush64).
5. **Cache line is 64 B.** Flush64 is at ccache base 0x0201_0000 + **0x200** = **0x0201_0200**. It takes a 64-bit physical address and flushes (writes back and invalidates) the 64-byte block in L2 **and L1**, because L2 is inclusive of L1D (U74 manual §13.4.9 / §13.2.7). Flush32 is at +0x240 and takes the address >> 4.

---

## 1. Non-coherent DMA in mainline Linux on JH7110

### 1.1 Device tree

**`ML/arch/riscv/boot/dts/starfive/jh7110.dtsi`, `soc` node and `ccache` node**

The `soc` node has `compatible = "simple-bus"; ... ranges;`. It has **no `dma-noncoherent` and no `dma-ranges`**. The cache-controller node:

```dts
ccache: cache-controller@2010000 {
    compatible = "starfive,jh7110-ccache", "sifive,ccache0", "cache";
    reg = <0x0 0x2010000 0x0 0x4000>;
    interrupts = <1>, <3>, <4>, <2>;
    cache-block-size = <64>;
    cache-level = <2>;
    cache-sets = <2048>;
    cache-size = <2097152>;
    cache-unified;
};
```

- The U74 CPU nodes declare `d-cache-block-size = <64>` and `next-level-cache = <&ccache>`.
- A grep of `jh7110.dtsi`, `jh7110-common.dtsi` and `jh7110-starfive-visionfive-2.dtsi` found **no** `dma-noncoherent`, `dma-coherent`, `reserved-memory`, `shared-dma-pool` or GPU node.
- Memory is declared in `ML/arch/riscv/boot/dts/starfive/jh7110-common.dtsi` as `memory@40000000 { reg = <0x0 0x40000000 0x1 0x0>; }`.

**Default coherency**
- `ML/arch/riscv/Kconfig` line ~21: `select ARCH_DMA_DEFAULT_COHERENT`.
- `ML/drivers/of/address.c`, `of_dma_is_coherent()`: it walks the parents for `dma-coherent` or `dma-noncoherent` and otherwise `return dma_default_coherent;`.
- So on JH7110 every device is coherent in mainline.

**Upstream position.** Conor Dooley (RISC-V DT maintainer), reviewing the JH7110 ccache patch, said that "there's no peripherals currently supported on this platform that need non-coherent DMA". Source: https://patchew.org/linux/20260430035259.3402954-1-domibel@debian.org/

**Contrast: JH7100, where mainline does handle non-coherence**
- `ML/arch/riscv/boot/dts/starfive/jh7100.dtsi`: the `soc` node has `dma-noncoherent;`.
- `ML/arch/riscv/boot/dts/starfive/jh7100-common.dtsi` uses a global DMA pool in the uncached alias:

```dts
reserved-memory {
    dma-reserved@fa000000 { reg = <0x0 0xfa000000 0x0 0x1000000>; no-map; };
    linux,dma@107a000000 {
        compatible = "shared-dma-pool";
        reg = <0x10 0x7a000000 0x0 0x1000000>;
        no-map;
        linux,dma-default;
    };
};
soc {
    dma-ranges = <0x00 0x80000000 0x00 0x80000000 0x00 0x7a000000>,
                 <0x00 0xfa000000 0x10 0x7a000000 0x00 0x01000000>,
                 <0x00 0xfb000000 0x00 0xfb000000 0x07 0x85000000>;
};
```

- Kconfig side, `ML/arch/riscv/Kconfig.errata`, `ERRATA_STARFIVE_JH7100`: `depends on !DMA_DIRECT_REMAP`, `depends on NONPORTABLE`, and it selects `DMA_GLOBAL_POOL`, `RISCV_DMA_NONCOHERENT`, `RISCV_NONSTANDARD_CACHE_OPS`, `CACHEMAINT_FOR_DMA` and `SIFIVE_CCACHE`. Its help text says JH7100 "has caches that are non-coherent with respect to peripheral DMAs ... needs non-standard cache operations through the SiFive cache controller."
- On JH7100, the uncached alias of DRAM 0x0_8000_0000 is at 0x10_0000_0000.
- **No equivalent exists for JH7110 in mainline.**

### 1.2 Code path: `arch/riscv/mm/dma-noncoherent.c`

File: `ML/arch/riscv/mm/dma-noncoherent.c`. The cache-op helpers prefer registered non-standard ops and otherwise fall back to Zicbom (`ALT_CMO_OP`):

```c
static inline void arch_dma_cache_wback(phys_addr_t paddr, size_t size)
{
	void *vaddr = phys_to_virt(paddr);
#ifdef CONFIG_RISCV_NONSTANDARD_CACHE_OPS
	if (unlikely(noncoherent_cache_ops.wback)) {
		noncoherent_cache_ops.wback(paddr, size);
		return;
	}
#endif
	ALT_CMO_OP(CLEAN, vaddr, size, riscv_cbom_block_size);
}
/* arch_dma_cache_inv -> .inv or ALT_CMO_OP(INVAL...)        */
/* arch_dma_cache_wback_inv -> .wback_inv or ALT_CMO_OP(FLUSH...) */
```

Sync policy (`arch_sync_dma_clean_before_fromdevice()` and `arch_sync_dma_cpu_needs_post_dma_flush()` both return `true`):

| Call | DMA_TO_DEVICE | DMA_FROM_DEVICE | DMA_BIDIRECTIONAL |
|---|---|---|---|
| `arch_sync_dma_for_device` | wback | wback (clean before from-device; falls through) | wback (inv deferred to for_cpu) |
| `arch_sync_dma_for_cpu` | nothing | inv | inv |

Other functions in the same file:
- `arch_dma_prep_coherent(page, size)`: runs `noncoherent_cache_ops.wback_inv(page_to_phys(page), size)`, or `ALT_CMO_OP(FLUSH, ...)`.
- `arch_setup_dma_ops`: if the device is non-coherent and `!noncoherent_supported`, it taints with "device non-coherent but no non-coherent operations supported".
- `riscv_noncoherent_supported()`: `WARN(!riscv_cbom_block_size, ...)` and then `noncoherent_supported = true`.
- `riscv_set_dma_cache_alignment()`: sets `dma_cache_alignment = 1` if non-coherent DMA is not supported. Otherwise it stays `ARCH_DMA_MINALIGN`, which is `L1_CACHE_BYTES` = 64 per `ML/arch/riscv/include/asm/cache.h` (`L1_CACHE_SHIFT 6`).

Kconfig (`ML/arch/riscv/Kconfig`):
- `config RISCV_DMA_NONCOHERENT` selects `ARCH_HAS_DMA_PREP_COHERENT`, `ARCH_HAS_SETUP_DMA_OPS`, `ARCH_HAS_SYNC_DMA_FOR_CPU`, `ARCH_HAS_SYNC_DMA_FOR_DEVICE`, and `DMA_BOUNCE_UNALIGNED_KMALLOC if SWIOTLB`.
  - It does **not** select `ARCH_HAS_DMA_SET_UNCACHED`. No riscv Kconfig in mainline selects it (grep found nothing).
- `config RISCV_NONSTANDARD_CACHE_OPS` is a bool with "function pointer support for non-standard noncoherent systems".
- `config RISCV_ISA_ZICBOM` is `default y` and selects `RISCV_DMA_NONCOHERENT` **and `DMA_DIRECT_REMAP`**.

### 1.3 Cache ops registered by `drivers/cache/sifive_ccache.c`

File: `ML/drivers/cache/sifive_ccache.c`.

```c
#define SIFIVE_CCACHE_FLUSH64 0x200
#define SIFIVE_CCACHE_FLUSH32 0x240
#define SIFIVE_CCACHE_LINE_SIZE 64
...
static const struct of_device_id sifive_ccache_ids[] = {
	{ .compatible = "eswin,eic7700-l3-cache", .data = (void *)(QUIRK_NONSTANDARD_CACHE_OPS) },
	{ .compatible = "sifive,fu540-c000-ccache" },
	{ .compatible = "sifive,fu740-c000-ccache" },
	{ .compatible = "starfive,jh7100-ccache",
	  .data = (void *)(QUIRK_NONSTANDARD_CACHE_OPS | QUIRK_BROKEN_DATA_UNCORR) },
	{ .compatible = "starfive,jh7110-ccache",
	  .data = (void *)(QUIRK_NONSTANDARD_CACHE_OPS) },
	{ .compatible = "sifive,ccache0" },
	{ /* end of table */ }
};

#ifdef CONFIG_RISCV_NONSTANDARD_CACHE_OPS
static void ccache_flush_range(phys_addr_t start, size_t len)
{
	phys_addr_t end = start + len;
	phys_addr_t line;

	if (!len)
		return;

	mb(); /* complete earlier memory accesses before the cache flush */
	for (line = ALIGN_DOWN(start, SIFIVE_CCACHE_LINE_SIZE); line < end;
			line += SIFIVE_CCACHE_LINE_SIZE) {
#ifdef CONFIG_32BIT
		writel_relaxed(line >> 4, ccache_base + SIFIVE_CCACHE_FLUSH32);
#else
		writeq_relaxed(line, ccache_base + SIFIVE_CCACHE_FLUSH64);
#endif
	}
	mb(); /* issue later memory accesses after the cache flush */
}

static const struct riscv_nonstd_cache_ops ccache_mgmt_ops __initconst = {
	.wback = &ccache_flush_range,
	.inv = &ccache_flush_range,
	.wback_inv = &ccache_flush_range,
};
#endif
```

`sifive_ccache_init()` is an `arch_initcall`. It `ioremap`s reg[0], reads `cache-level`, and then does:

```c
#ifdef CONFIG_RISCV_NONSTANDARD_CACHE_OPS
	if (quirks & QUIRK_NONSTANDARD_CACHE_OPS) {
		riscv_cbom_block_size = SIFIVE_CCACHE_LINE_SIZE;
		riscv_noncoherent_supported();
		riscv_noncoherent_register_cache_ops(&ccache_mgmt_ops);
	}
#endif
```

**Answer to "is invalidate implemented as flush?" Yes.** The ccache has no pure-invalidate-by-address operation, so `.inv` is the same write-back-and-invalidate. This is why Linux cleans before `DMA_FROM_DEVICE`: an invalidate that writes back must not later overwrite device-written data with stale dirty lines.

**History.** Commit log: `ML/../log/drivers/cache/sifive_ccache.c`.
- `8e2501e1494c` "cache: sifive_ccache: Add StarFive JH7110 SoC support", Dominique Belhachemi, merged 2026-05-21. https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/commit/?id=8e2501e1494c8d27f62eb8d36bba5af465f48962
  - Message: "does not have the data-uncorrectable ECC quirk that JH7100 has, so only QUIRK_NONSTANDARD_CACHE_OPS is set".
  - Motivation given on the list: the BXE-4-32 GPU. "sifive,ccache0 matches but doesn't pass QUIRK_NONSTANDARD_CACHE_OPS, so riscv_noncoherent_register_cache_ops() is never called". Sources: https://lkml.indiana.edu/2604.3/13022.html and https://patchew.org/linux/20260430035259.3402954-1-domibel@debian.org/
  - Conor applied it to riscv-soc-for-next.
- `941327ca5ddd` "cache: sifive_ccache: Optimize cache flushes", Samuel Holland, 2025-09: one fence before and one after instead of one per line, about 15% faster. https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/commit/?id=941327ca5ddd45cfc4dd960cbbabed9e2b5cb1b0

**Kconfig caveat** (`ML/drivers/cache/Kconfig`, `ML/arch/riscv/Kconfig.socs`):
- `SIFIVE_CCACHE` (`depends on ARCH_SIFIVE || ARCH_STARFIVE`) does **not** select `RISCV_NONSTANDARD_CACHE_OPS`.
- `SOC_STARFIVE` selects only `PINCTRL`, `RESET_CONTROLLER` and `ARM_AMBA`.
- `RISCV_NONSTANDARD_CACHE_OPS` is enabled only if something else selects it: `ERRATA_STARFIVE_JH7100`, `ERRATA_THEAD_CMO`, `AX45MP_L2_CACHE` or `STARFIVE_STARLINK_CACHE`. A JH7110-only config therefore may not get the hook. This is an inference from Kconfig and was not tested.

---

## 2. Uncached / write-combine mappings without Svpbmt

### 2.1 Hardware: the uncached alias exists

**JH7110 TRM, System Memory Map.** StarFive JH-7110 TRM, Preliminary V2, 2023/4/24, Doc ID JH7110-TRMEN-001. https://doc-en.rvspace.org/JH7110/TRM/JH7110_TRM/system_memory_map.html

| Start | End | Size | Attr | Device |
|---|---|---|---|---|
| 0x00_4000_0000 | 0x02_3FFF_FFFF | 8GB | RWX C A N | **DDR for memory port** (cached) |
| 0x02_4000_0000 | 0x04_3FFF_FFFF | 8GB | | Reserved |
| 0x04_4000_0000 | 0x06_3FFF_FFFF | 8GB | RWX N | **DDR for system port** (uncached alias) |
| 0x09_0000_0000 | ... | | | PCIe0/1 64-bit windows and config |

**U74 core-complex view.** https://doc-en.rvspace.org/JH7110/TRM/JH7110_TRM/u74_memory_map.html
- 0x00_4000_0000–0x04_3FFF_FFFF: 16GB, "Memory port".
- 0x04_4000_0000–0x08_3FFF_FFFF: 16GB, "RW A", "System port".

**U74 PMAs.** SiFive U74 Core Complex Manual 21G3.02.00, mirror at https://www.scs.stanford.edu/~zyedidia/docs/sifive/sifive-u74.pdf, PMA table.
- Memory Port: "Atomics+LR/SC, Data Cacheable, Instruction Cacheable".
- System Port: "Read, Write, Execute — Instruction Cacheable". This means **not data-cacheable**.
- The manual lists **no** atomics for the System Port, while the JH7110 TRM U74 table marks it "A". The two sources conflict, so treat AMO/LR-SC on the alias as unsupported.

**Alias formula.** `uncached_PA = cached_PA + 0x4_0000_0000`, i.e. bit 34 of the PA, PPN bit 32.

**Corroborating sources**
- Bo Gan, "[RFC PATCH 0/6] riscv: support EIC770X/JH7110 noncoherent devices with XPbmtUC", 2026-03-13. https://lists.infradead.org/pipermail/linux-riscv/2026-March/087104.html and 087090.html
  - "On JH7110, GPU/VOUT/VPU/ISP are routed to the sys port, making them not cache-coherent."
  - "the aliased UC region happens to be offsetted by 2^34".
- v2 of the same series, 2026-03-15: https://lists.infradead.org/pipermail/linux-riscv/2026-March/087202.html
- DT patch 5/6: https://lists.infradead.org/pipermail/linux-riscv/2026-March/087119.html
  - It adds `riscv,xpbmt-uncache-bit = <32>;` to `jh7110.dtsi`.
  - Its commit message map: `[0x40000000, 0x2_40000000) Cached Mem`, `[0x4_40000000, 0x6_40000000) Uncached Mem UC+`.

### 2.2 Mainline Linux: no uncached mapping on JH7110

**What the "uncached" pgprots do.** `ML/arch/riscv/include/asm/pgtable.h`:

```c
static inline pgprot_t pgprot_writecombine(pgprot_t _prot)
{ unsigned long prot = pgprot_val(_prot);
  prot &= ~_PAGE_MTMASK; prot |= _PAGE_NOCACHE; return __pgprot(prot); }
#define pgprot_dmacoherent pgprot_writecombine
```

`ML/arch/riscv/include/asm/pgtable-64.h` defines `_PAGE_NOCACHE` as `riscv_page_nocache()` using `ALT_SVPBMT(val, _PAGE_NOCACHE)`. `ML/arch/riscv/include/asm/errata_list.h`:

```c
#define ALT_SVPBMT(_val, prot)						\
asm(ALTERNATIVE_2("li %0, 0\t\nnop",					\
		  "li %0, %1\t\nslli %0,%0,%3", 0,			\
			RISCV_ISA_EXT_SVPBMT, CONFIG_RISCV_ISA_SVPBMT,	\
		  "li %0, %2\t\nslli %0,%0,%4", THEAD_VENDOR_ID,	\
			ERRATA_THEAD_MAE, CONFIG_ERRATA_THEAD_MAE)	\
```

**Consequence:** on U74, which has neither Svpbmt nor XTheadMae, `_PAGE_NOCACHE`, `_PAGE_IO` and `_PAGE_MTMASK` evaluate to **0**. `pgprot_writecombine`, `pgprot_noncached` and `pgprot_dmacoherent` therefore leave the PTE as **normal cached memory**.

**What is not present in mainline for JH7110**
- `ARCH_HAS_DMA_SET_UNCACHED` / `arch_dma_set_uncached`: grep of `ML/arch/riscv` found nothing.
- A JH7110 `shared-dma-pool`, `DMA_GLOBAL_POOL` or `dma-ranges` to the alias: not found. Only JH7100 has one (§1.1).
- Use of the 0x4_4000_0000 alias: **not found in mainline.**

**Proposals not merged** (not in mainline, not in linux-next, checked 2026-12-18)
- Samuel Holland, "[PATCH v2 00/18] riscv: Memory type control for platforms with physical memory aliases", 2025-10. https://patchew.org/linux/20251009015839.3460231-1-samuel.holland@sifive.com/20251009015839.3460231-18-samuel.holland@sifive.com
  - Adds a `riscv,physical-memory-regions` DT property, for example on JH7100: `<0x10 0x00000000 0x08 0x00000000 (PMA_RWX | PMA_NONCACHEABLE_MEMORY | PMR_ALIAS(1)) 0x0>`.
  - Linux then rewrites the PPN to the alias when building PTEs that request NC/IO.
  - `include/dt-bindings/riscv/physical-memory.h` returns 404 on both torvalds and linux-next.
- Bo Gan, XPbmtUC (above): emulates Svpbmt with one PPN bit (bit 32 for JH7110). `grep -i xpbmt` of mainline and linux-next `arch/riscv/errata/sifive/errata.c` found nothing.

**Related display patch.** Dominique Belhachemi, "[PATCH] drm: verisilicon: support non-coherent DMA framebuffers" (DC8200 on JH7110), uses flush with dirty tracking. Icenowy Zheng replied that it would be better to use "proper uncached memory support", and that for PowerVR coherent memory is "usually implemented as uncached memory". Source: https://lkml.iu.edu/2605.0/08387.html

### 2.3 StarFive downstream kernel

**5.15 (`JH7110_VisionFive2_devel`) used the alias**

`DS(JH7110_VisionFive2_devel)/arch/riscv/boot/dts/starfive/jh7110.dtsi`:

```dts
cachectrl: cache-controller@2010000 {
    compatible = "sifive,fu740-c000-ccache", "cache";
    reg = <0x0 0x2010000 0x0 0x4000 0x0 0x8000000 0x0 0x2000000 0x0 0xa000000 0x0 0x2000000>;
    ...
    uncached-offset = <0x4 0x00000000>;
};
```

The extra `reg` entries are 0x0800_0000 (L2 LIM) and 0x0A00_0000 (L2 Zero Device). The coherent peripherals carry explicit `dma-coherent`: USB, DMA, sec_dma, crypto, sdio0/1, jpu, vpu_dec, vpu_enc. Everything else, including the GPU and display, defaulted to non-coherent.

`DS(JH7110_VisionFive2_devel)/drivers/soc/sifive/sifive_l2_cache.c`:

```c
void *sifive_l2_set_uncached(void *addr, size_t size)
{
	phys_addr_t phys_addr = __pa(addr) + uncached_offset;
	...
	mem_base = memremap(phys_addr, size, MEMREMAP_WT);
```

Probe: `if (!of_property_read_u64(np, "uncached-offset", &offset)) { uncached_offset = offset; static_branch_enable(&sifive_l2_handle_noncoherent_key); ...}`

`DS(JH7110_VisionFive2_devel)/arch/riscv/mm/dma-noncoherent.c`:
- `arch_sync_dma_for_device` and `arch_sync_dma_for_cpu` both call `sifive_l2_flush_range()`, i.e. Flush64.
- `arch_dma_set_uncached` calls `sifive_l2_set_uncached`.
- `arch_dma_prep_coherent` does a memset to 0 and then an L2 flush.

`DS(JH7110_VisionFive2_devel)/arch/riscv/Kconfig`: `RISCV_DMA_NONCOHERENT` is `default SOC_STARFIVE` and selects `ARCH_HAS_DMA_SET_UNCACHED`, `ARCH_HAS_DMA_CLEAR_UNCACHED` **and `DMA_DIRECT_REMAP`**.

Caveat from reading the code (not tested): in that tree's `kernel/dma/direct.c`, the `DMA_DIRECT_REMAP && !coherent` branch comes *before* the `arch_dma_set_uncached` branch. It remaps with `dma_pgprot()` → `pgprot_dmacoherent` → the generic fallback `pgprot_noncached(prot) = (prot)`, which is cached. So in 5.15 `dma_alloc_coherent` may not actually reach the alias path. Not verified at runtime.

**6.6 and 6.12 (`JH7110_VisionFive2_6.6.y_devel`, `..._6.12.y_devel`) dropped the alias**
- `jh7110.dtsi` ccache node: `compatible = "starfive,jh7110-ccache", "sifive,ccache0", "cache"` with three `reg` entries (ctrl, 0x0800_0000, 0x0A00_0000). It has **no `uncached-offset`**.
- `drivers/soc/sifive/sifive_ccache.c` still has `sifive_ccache_set_uncached()` with `__pa(addr) + uncached_offset` and `memremap(..., MEMREMAP_WT)`, plus `sifive_l2_flush64_range()`, which is exported for the GPU driver.
- `arch/riscv/mm/dma-noncoherent.c` hooks `arch_dma_set_uncached` to `sifive_ccache_set_uncached` behind the static key.
- With no `uncached-offset` in the DT, the key stays off and the alias is unused.
- The board DT (`jh7110-starfive-visionfive-2.dtsi`) has only a 512 MB CMA `shared-dma-pool` at alloc-ranges 0x7000_0000, which is cached.

---

## 3. What `dma_alloc_coherent` returns, and what the PowerVR driver does

### 3.1 `dma_alloc_coherent` in mainline

File: `ML/kernel/dma/direct.c`, `dma_direct_alloc()`.
- **For a coherent device (every JH7110 device in mainline):** it skips the `!dev_is_dma_coherent(dev)` block and returns `cpu_addr = page_address(page)`. That is ordinary cached linear-map memory; no sync is needed because the device is assumed to snoop.
- **For a non-coherent device**, the code is:

```c
if (IS_ENABLED(CONFIG_DMA_GLOBAL_POOL))
	return dma_alloc_from_global_coherent(dev, size, dma_handle);   /* JH7100 path */
set_uncached = IS_ENABLED(CONFIG_ARCH_HAS_DMA_SET_UNCACHED);
remap = IS_ENABLED(CONFIG_DMA_DIRECT_REMAP);
...
if (remap) {
	pgprot_t prot = dma_pgprot(dev, PAGE_KERNEL, attrs);
	arch_dma_prep_coherent(page, size);          /* ccache Flush64 wback_inv */
	cpu_addr = dma_common_contiguous_remap(page, size, prot, ...);
}
```

On a non-coherent JH7110 device with a default config (Zicbom=y → `DMA_DIRECT_REMAP`), the remap uses `pgprot_dmacoherent`. Per §2.2 that is still cached on U74. The result is a vmap alias that is *cached*, flushed once at allocation, and **not actually coherent**. This conclusion follows from the code; I found no mainline discussion of this exact failure.

### 3.2 PowerVR driver, mainline `drivers/gpu/drm/imagination`

**BO allocation.** `ML/drivers/gpu/drm/imagination/pvr_gem.c`, `pvr_gem_object_create()`:

```c
if (device_get_dma_attr(drm_dev->dev) == DEV_DMA_COHERENT)
	flags |= PVR_BO_CPU_CACHED;
shmem_obj = drm_gem_shmem_create(drm_dev, size);
shmem_obj->map_wc = !(flags & PVR_BO_CPU_CACHED);
...
sgt = drm_gem_shmem_get_pages_sgt(shmem_obj);
dma_sync_sgtable_for_device(drm_dev->dev, sgt, DMA_BIDIRECTIONAL);
pvr_gem_object_zero(pvr_obj);
```

**Kernel vmap.** `pvr_gem_object_vmap` / `pvr_gem_object_vunmap`: if `PVR_BO_CPU_CACHED`, they call `dma_sync_sgtable_for_cpu` and `dma_sync_sgtable_for_device` with `DMA_BIDIRECTIONAL`.

**Write-combine in the shmem helper.** `ML/drivers/gpu/drm/drm_gem_shmem_helper.c`: `map_wc` leads to `pgprot_writecombine` for vmap and mmap. Pages are only made WC via `set_pages_array_wc` on `#ifdef CONFIG_X86`; the comment reads "Allocating WC pages which are correctly flushed is only supported on x86".

**MMU page-table pages.** `ML/drivers/gpu/drm/imagination/pvr_mmu.c`:
- `pvr_mmu_backing_page_init` does `prot = PAGE_KERNEL; if (device_get_dma_attr(dev) != DEV_DMA_COHERENT) prot = pgprot_writecombine(prot);`, then `vmap`, then `dma_map_page(..., DMA_TO_DEVICE)`.
- `pvr_mmu_backing_page_sync` does `dma_sync_single_for_device(..., DMA_TO_DEVICE)`.

**Platform handling.**
- `ML/drivers/gpu/drm/imagination/pvr_drv.c` compatibles: `thead,th1520-gpu`, `img,img-rogue`, `img,img-axe`.
- **No StarFive/JH7110 compatible**, and `ML/Documentation/devicetree/bindings/gpu/img,powervr-rogue.yaml` has no starfive entry either.
- TH1520 is handled through DT and arch support, not the driver: `ML/arch/riscv/boot/dts/thead/th1520.dtsi` puts `dma-noncoherent;` on `soc`.
- `ERRATA_THEAD_CMO` (`ML/arch/riscv/Kconfig.errata`) selects `DMA_DIRECT_REMAP`, `RISCV_DMA_NONCOHERENT` and `RISCV_NONSTANDARD_CACHE_OPS`.
- `ERRATA_THEAD_MAE` gives real NC PTE bits, so `pgprot_writecombine` *works* on TH1520 and not on JH7110.

**Summary:** the mainline pvr driver relies on (a) a working `pgprot_writecombine` and (b) `dma_sync_*` for non-coherent devices. On JH7110, (b) can be made to work through ccache Flush64, but (a) silently gives cached mappings. For JH7110 GPU bring-up, Belhachemi patched the pvr driver, the DT and the ccache driver (https://lkml.indiana.edu/2604.3/13022.html). The pvr patch itself was not found in mainline.

### 3.3 Downstream GPU driver (img-rogue)

`DS(JH7110_VisionFive2_6.6.y_devel)/drivers/gpu/drm/img/img-rogue/services/system/rogue/sf_7110/sysconfig.c`:

```c
extern void sifive_l2_flush64_range(unsigned long start, unsigned long len);
void do_sifive_l2_flush64_range(unsigned long start, unsigned long len)
{ sifive_l2_flush64_range(ALIGN_DOWN(start, 64), len + start % 64); }
...
psDevConfig->eCacheSnoopingMode = PVRSRV_DEVICE_SNOOP_EMULATED;
...
case PVRSRV_CACHE_OP_INVALIDATE: do_sifive_l2_flush64_range(sCPUPhysStart.uiAddr, len); break;
case PVRSRV_CACHE_OP_CLEAN:
case PVRSRV_CACHE_OP_FLUSH:      do_sifive_l2_flush64_range(sCPUPhysStart.uiAddr, len); break;
...
gsDevices[0].pfnHostCacheMaintenance = SysDevHost_Cache_Maintenance;
```

- The physical heap is UMA with an identity CPU↔device PA translation.
- `.../services/server/env/linux/osfunc_riscv.c` routes `OSCPUCacheFlush/Clean/InvalidateRangeKM` to that hook and returns `OS_CACHE_OP_ADDR_TYPE_PHYSICAL`.
- In short, the downstream GPU stack does **explicit Flush64 maintenance on cached memory**, with invalidate also done as flush. It does not use the uncached alias.

---

## 4. Cache line size and the Flush64 register

**From `ML/drivers/cache/sifive_ccache.c`**
- `SIFIVE_CCACHE_LINE_SIZE 64`.
- `SIFIVE_CCACHE_FLUSH64 0x200`, `SIFIVE_CCACHE_FLUSH32 0x240`.
- Other registers: CONFIG 0x00 (banks, ways, log2 sets, log2 block bytes), WAYENABLE 0x08, ECCINJECTERR 0x40, ECC fix/fail registers at 0x100–0x168.

**Base address and size**
- JH7110 ccache base is 0x0201_0000, size 0x4000 (`jh7110.dtsi`), so **Flush64 = 0x0201_0200**.
- 64-bit: write the **physical** address of any byte in the line with a single 64-bit store. 32-bit: write PA >> 4 to Flush32.
- The DT gives 2 MiB, unified, level 2, 2048 sets (`cache-size = <2097152>`, `cache-sets = <2048>`). 16 ways follows from 2 MiB / (2048 sets × 64 B); that is arithmetic, not a stated source.
- L1D on each U74 is 32 KiB with 64 B blocks and 64 sets (`d-cache-*` in `jh7110.dtsi`).

**Semantics.** U74 Core Complex Manual 21G3.02.00 §13.4.9, mirror above:
- "Flush64 is a 64-bit write-only register that flushes the cache block containing the address written. Flush32 ... the written address left shifted by 4 bytes."
- "all bits must be written in a single access for the flush to take effect."
- "The flush operation performs a write-back and invalidate, meaning the contents are written to memory and L2 and L1 cache lines are then invalidated."

**Inclusion and L1 instructions**
- §13.2.7 and §3.4.3: "The SiFive L2 Cache is ... inclusive of the L1 data cache." That is why an L2 flush covers L1D.
- `CFLUSH.D.L1` / `CDISCARD.D.L1` (§6.1) are **M-mode only** and act on L1 only.
- §13.5: for ranges, "it is recommended to use the flush-by-address function in the L2 Controller".

**Ordering.** Linux uses `mb()`, i.e. `fence iorw,iorw`, before and after the loop and relaxed MMIO stores inside it (commit 941327ca5ddd above).

---

## 5. Recommendation for minikern (no Svpbmt, no Zicbom)

1. **Implement "uncached" areas by mapping the system-port alias.**
   - For an uncached area page at DRAM PA `p` (0x4000_0000 ≤ p < 0x2_4000_0000), put PPN(`p + 0x4_0000_0000`) in the PTE, using normal PTE bits. The U74 PMA marks that region non-data-cacheable, so the hardware enforces uncached access without Svpbmt.
   - Give devices the **original** PA `p` (identity DMA addressing, as in the downstream UMA heap). The alias is only the CPU's view.
   - This is the mechanism behind StarFive 5.15 (`uncached-offset = <0x4 0x0>`), Bo Gan's XPbmtUC (UC bit 32 = PA bit 34), and Holland's PMA-alias series. Mainline has not adopted any of them yet.
2. **Before first uncached use, and before the page returns to the cached pool, flush the range via ccache Flush64** (0x0201_0200), stepping 64 B, with `fence` before and after. This removes stale or dirty cached-alias lines from L2 and L1D; it is what `arch_dma_prep_coherent` does. Do not touch the page through its cached linear-map alias while it is an uncached area. If possible, unmap it from the kernel direct map, or at least never access it there, to avoid re-allocation of cached lines. Mainline's `dma_direct_alloc` plus `arch_dma_prep_coherent` follow the same discipline.
3. **Keep "cached + explicit maintenance" as a second mode for streaming DMA**, which is what mainline and the downstream GPU driver do:
   - to-device: Flush64 the range.
   - from-device: Flush64 before handing the buffer over (clean-before-from-device) **and** again before the CPU reads it.
   - There is no pure invalidate, so a buffer whose dirty lines the CPU still needs must not be "invalidated".
   - Align DMA buffers to 64 B (`ARCH_DMA_MINALIGN`).
4. **Avoid atomics (AMO, LR/SC) and instruction fetch on uncached areas.** The U74 PMA table gives the System Port no atomics. The JH7110 TRM's "RW A" in its U74 table conflicts with that, so be conservative.
5. **The alias covers only the 8 GB memory-port DDR window.** Check `memory@` bounds: VisionFive 2 boards have ≤ 8 GB at 0x4000_0000.
6. **The "write-combine" attribute cannot be expressed separately on this SoC.** Treat WC as uncached (alias), or as cached + flush for CPU-written, device-read buffers such as framebuffers.
7. **Make sure S-mode can reach the ccache MMIO.** Linux `ioremap`s it from S-mode, so stock OpenSBI permits access to 0x0201_0000. Alternatively, put the flush loop in your own M-mode or SBI layer.
