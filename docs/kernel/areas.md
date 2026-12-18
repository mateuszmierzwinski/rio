# Areas — minikern's kernel memory objects (plan K2)

An **area** is a named, refcounted region of memory with an owner (the kernel or a process), a lock mode
(`NO_LOCK` pageable, `FULL_LOCK` wired, `CONTIGUOUS` wired and physically contiguous) and a cache
attribute. It is modelled on BeOS/Haiku areas (`docs/gpu/GPU_BRINGUP_TASKS.md`, K2). Its users are the
GPU driver's DMA allocator (C0), GPU page tables (C3), firmware sections (C4) and buffer objects (C7).

- **§1 (this file, K2.2):** the hardware facts the cache attribute has to be built on.
- **§2 (K2.1):** the design note: API, lock modes, cache attributes, ownership. **Matt approves it
  before any code (K2.3).**

## 1. DMA coherency and uncached memory on the JH7110 (plan K2.2)

The question: the U74 has no Svpbmt (no page-table memory types) and no Zicbom (no cache-block
instructions). How can the JH7110 do non-coherent DMA, and is there any truly uncached mapping? The
answer below comes from how mainline Linux and StarFive's kernel do it. Full notes, with a path or URL
for every fact: `docs/kernel/research/2026-12-18-dma-coherency.md`.

### 1.1 What the hardware offers

| Fact | Value | Source |
|---|---|---|
| Cache line | 64 bytes | `sifive_ccache.c`; matches `kernel/src/arch/riscv/cache.h` |
| Cache maintenance from S-mode | **only the L2 controller's Flush64**: write a physical address to `ccache + 0x200` (one 64-bit store per line) to write back **and** invalidate that line in L2 and, because L2 is inclusive, in L1D | mainline `drivers/cache/sifive_ccache.c`; SiFive U74 manual §13.4.9 |
| L1 flush instructions | M-mode only (`CFLUSH.D.L1`) | U74 manual |
| Pure invalidate | **none**: "invalidate" is a flush (write back + invalidate) | mainline registers `ccache_flush_range` for wback, inv and wback_inv alike |
| **Uncached DRAM alias** | "DDR for system port" at **`0x4_4000_0000`–`0x6_3FFF_FFFF`**: the 8 GiB DRAM window at `0x4000_0000` again, **+`0x4_0000_0000`**, not data-cacheable | JH7110 TRM, System Memory Map; U74 manual (system port: instruction-cacheable only) |
| Atomics on the alias | conflicting sources: the U74 manual lists none for the system port, the TRM marks it "A". **Treat as unsupported** | both manuals |
| Which devices are non-coherent | the GPU, display, video codecs and ISP sit on the system port and **do not snoop** the CPU caches | Bo Gan's XPbmtUC cover letter; StarFive's GPU glue flushes L2 around every GPU access |

minikern already has the Flush64 path: `kernel/CLAUDE.md` §3 measured a full 1080p frame (8.3 MB) in
~2.0 ms for the display.

### 1.2 What Linux does with it

- **Mainline treats every JH7110 device as coherent.** No node carries `dma-noncoherent`, so
  `dma_alloc_coherent` returns ordinary cached memory. The RISC-V device-tree maintainer has said no
  currently supported JH7110 peripheral needs non-coherent DMA (the GPU is not yet supported).
- **Mainline can produce no truly uncached mapping here.** Without Svpbmt, `pgprot_writecombine` and
  `pgprot_noncached` evaluate to ordinary cached page-table entries. Two series would use the alias
  (Bo Gan's XPbmtUC, March 2026; Samuel Holland's physical-memory aliases, October 2025); neither is
  in mainline or linux-next.
- **StarFive's 5.15 kernel used the alias.** It did so through `uncached-offset = <0x4 0x0>` on the cache
  node and `arch_dma_set_uncached`. Its 6.6 and 6.12 kernels dropped it.
- **The pvr driver on a non-coherent device** uses cached shmem pages with `dma_sync_sgtable_*`, maps
  its MMU pages write-combined, and calls `dma_sync_single_for_device`. Imagination traced the VF2
  fragment-job hangs to two places where it lacked that maintenance (`docs/gpu/jh7110-gpu-hw.md`).
- **StarFive's own GPU driver** keeps everything cached and calls the L2 Flush64 range around every
  hand-over to and from the GPU.

### 1.3 Consequences for the area design (input to K2.1)

1. **Two ways to give a device memory, both real on this SoC:**
   - **cached + explicit maintenance.** The CPU maps the ordinary address; `area_sync_for_device`
     flushes the range before the device reads it, and `area_sync_for_cpu` flushes it again before the
     CPU reads what the device wrote. Because there is no pure invalidate, a sync for the CPU also
     writes back any dirty CPU lines, which is harmless only if the CPU did not write the region while
     the device owned it. That rule becomes part of the API contract.
   - **uncached through the alias.** The CPU's page-table entries point at `PA + 0x4_0000_0000`, and
     the device is given the plain `PA`. No sync is ever needed. Before a frame becomes uncached it is
     flushed, so no stale dirty line can later be written over device data. Before it goes back to
     cached use it is flushed again. While a frame is uncached, nothing may touch it through its cached
     linear-map address: that address would fill a cache line behind the device's back.
2. **"Write-combine" is "uncached" here**: the SoC cannot express the difference.
3. **No atomics or LR/SC on uncached areas.** The manuals conflict, so the API refuses or documents it.
4. **The alias covers only the 8 GiB DRAM window**, which is all of this board's memory.
5. **Everything above is a reading of manuals and source.** K2.3 begins by **measuring it on the board**:
   - a write through the alias is visible to a device without a flush;
   - a cached write is not visible until the flush;
   - an uncached read after a device write needs no maintenance.
   The design note (K2.1) is written against these facts and revised if the board disagrees.

## 2. Design note (plan K2.1)

_Not written yet. It needs K1.1 (the object registry). Matt approves it before K2.3._
