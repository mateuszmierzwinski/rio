# Areas — minikern's kernel memory objects (plan K2)

An **area** is a named, refcounted region of memory with an owner (the kernel or a process), a lock mode
(`NO_LOCK` pageable, `FULL_LOCK` wired, `CONTIGUOUS` wired and physically contiguous) and a cache
attribute. It is modelled on BeOS/Haiku areas (`docs/gpu/GPU_BRINGUP_TASKS.md`, K2). Its users are the
GPU driver's DMA allocator (C0), GPU page tables (C3), firmware sections (C4) and buffer objects (C7).

- **§1 (this file, K2.2):** the hardware facts the cache attribute has to be built on.
- **§2 (K2.1):** the design note: API, lock modes, cache attributes, ownership. Approved 2026-12-19.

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

### 1.4 Measured on the board (2026-12-19, K2.3)

`/proc/uncached_alias` (`kernel/aliastest.h`) and `tests/userland/alias`; the record is `refs/minikern/2026-12-19-uncached-alias.txt`.
1024 lines a time, 200 times, from every CPU in turn. No device was free to take part: the CPU plays it, through the alias.

| Question of §1.3 | Answer |
|---|---|
| Is a write through the alias in memory without a flush? | **Yes**, 1024 of 1024 lines every time |
| Is a cached write invisible until its flush? | **Yes, it needs the flush**: all lines are there after it. Before it none is, but for the odd line a cache writes back by itself (4 rounds in 200) |
| Does an uncached read after a device write need anything first? | **No**: fresh every time, even while the cache holds the old bytes |
| Does a flush reach data that is dirty in **another hart's** cache? | **Yes**, 200 of 200: a driver may sync from any hart |
| What do atomics do there? | `amoadd` and `sc` take a store access fault (cause 7), `lr` a load one (5): a clean fault, never a wrong value |
| Is the danger of §2.4 real? | **Yes**: a dirty cached line, flushed, replaces what the device wrote |

For 64 KiB: cached write 70 us and read 26 us, flush 80 us, write through the alias 83 us, read through it 160 us. **An uncached
area is about six times slower to read than a cached one that is in the cache**, and as fast to write as a cached one and its
flush: right for what the CPU writes and the device reads, wrong for reading results back.

## 2. Design note (plan K2.1)

**Status: approved by Matt on 2026-12-19**, with the corrections in §2.9. The board measurements
that the third decision waited for agree with it (§1.4).

### 2.1 What an area is

```c
enum area_lock  { AREA_NO_LOCK, AREA_FULL_LOCK, AREA_CONTIGUOUS };
enum area_cache { AREA_CACHED, AREA_UNCACHED };

struct area_request {
    const char *name;      /* required: `pvr_fw_heap` */
    uint64_t bytes;        /* rounded up to pages; 1 page to 1 GiB */
    enum area_lock lock;
    enum area_cache cache;
    struct uproc *owner;   /* NULL: the kernel */
};

int  area_create(const struct area_request *want, struct area **out);
void area_delete(struct area *a);            /* the creator's hold, given back once */
void area_get(struct area *a);               /* one more holder */
void area_put(struct area *a);               /* the last one frees it */

int  area_phys(const struct area *a, uint64_t offset, phys_t *phys, uint64_t *run);
int  area_map_kernel(struct area *a, void **at);          /* once; unmapped when it is freed */
int  area_map_user(struct area *a, struct uproc *p, uint32_t prot, virt_t *at);

void area_sync_for_device(struct area *a, uint64_t offset, uint64_t bytes);
void area_sync_for_cpu(struct area *a, uint64_t offset, uint64_t bytes);
```

- `area_phys` gives the physical address at `offset` and how many bytes from there are contiguous. Walking an area
  with it **is** the scatter list; there is no second structure to keep in step.
- Errors are `KERR_*`. A request the hardware cannot honour is refused, never weakened: an area that says `uncached`
  and is not would be found weeks later, as a GPU hang.
- The pure part (`core/area.h`: sizes, states, refcount, run merging) is host-tested. The frames, the mappings and the
  flushes are ports, so the tests can refuse any of them.

### 2.2 Lock modes

| Mode | Frames | For |
|---|---|---|
| `NO_LOCK` | come at the first touch of a user mapping, zeroed. `area_phys`, `area_map_kernel` and `uncached` are refused | memory no device sees |
| `FULL_LOCK` | all at `area_create`, anywhere; they stay until the area is freed | buffer objects, page tables, firmware memory |
| `CONTIGUOUS` | all at `area_create`, in one run | what a device cannot scatter |

**`NO_LOCK` is not swapped in this version.** Swap works on private pages of one process; a page of an area can be
mapped by several. No planned user needs it, and the mode keeps its meaning ("may be paged") when swap learns to.

**`CONTIGUOUS` takes from a pool reserved at boot**, 64 MiB (`minikern.contig=<MiB>`, default 64), and from ordinary memory
when the pool is full. A run found by searching depends on what ran before; a reserved one is there after any amount of
fragmentation, which is what K2.4 asks. The pool is 0.8 % of the board's memory. It lends nothing out meanwhile. Its
likely main user later is the display: three buffers of 1080p at 32 bits a pixel are 25 MB (Matt, 2026-12-19).

### 2.3 Cache attribute

- **`CACHED`**: ordinary mappings, and the two sync calls (§2.4).
- **`UNCACHED`**: every mapping the area gives, kernel or user, points at `PA + 0x4_0000_0000` (§1.1). The device is given
  `area_phys`, the plain address.
  - **What is known of it.** Mainline Linux and StarFive's 6.x kernels do not use the alias (§1.2). **Our oracle does, and only
    because it is patched:** it is mainline 7.3.9 with Bo Gan's out-of-tree XPbmtUC series (`patches/linux/7.3.9/0004`–`0007`,
    `CONFIG_ERRATA_SIFIVE_XPBMTUC`), where PTE bit 32 adds `0x4_0000_0000` to the physical address, and powervr's write-combined
    mappings get that bit. It says `Using XPbmtUC bit 32` at boot. With it the GPU's firmware boots; the same kernel without
    the option times out (`docs/gpu/BRINGUP_LOG.md#2026-12-18-a5-xpbmtuc`).
  - That shows the alias works for a CPU that writes and a GPU that reads, under that kernel. The three
    facts of §1.3 one by one, and for minikern, are measured in §1.4.
  - The frames are zeroed, then flushed, before the first mapping, and flushed again before they go back to the
    allocator.
  - **Nobody writes them through the direct map** while the area lives. `area_map_kernel` is the only way the kernel
    reaches them. A clean line the CPU fetched early is harmless: it is never written back. A dirty one would be.
  - No atomics: an `lr`/`sc` or AMO there takes an access fault (§1.4), which a user program gets as a signal.
  - **Only for a device that does not look in the caches**: the GPU and the display, on the system port. A device that does look
    (the DMA controller; GMAC and NVMe too, which work here without any flush) reads and writes through L2, and what the CPU does past the
    caches and what that device does then never meet: 0 of 6400 lines came through (§3). Such a device gets `CACHED`.
  - Where there is no alias, `UNCACHED` gives ordinary mappings, and `areas` shows `cache=uncached_as_cached`. Only QEMU is such
    a machine, and its devices are coherent. The path stays because every kernel test away from the board runs there
    (`kernel/test/*_qemu_test.sh`); if those go, it goes.

**One trap in our own code:** a user page-table entry of an uncached area holds an address outside RAM, and `munmap`, `fork`
and exit give frames back by the address in the entry. They must fold the alias to the frame first, in one helper, or
every such page is refused by the allocator and leaks. This gets a host test and a leak count in K2.5.

### 2.4 Sync, and who owns the bytes

A cached area belongs to the CPU or to the device, range by range:

1. The CPU writes. `area_sync_for_device(range)`: written back and dropped from the caches. **The range is the device's.**
2. The device works. The CPU neither reads nor writes the range.
3. The device says it is done. `area_sync_for_cpu(range)`: dropped from the caches. **The range is the CPU's.**

This hardware has no "invalidate without writing back" (§1.3), so a CPU write in step 2 can land on top of what the
device wrote. Ranges are widened to whole 64-byte lines, so **two owners never share a line**: drivers align to it.

Both calls end with a full fence, do nothing on an uncached area, and cost about 2 ms for 8 MB (measured, §1.1). A flush of
more than 256 KiB lets the kernel lock go between pieces; the caller's hold keeps the area alive.

### 2.5 Ownership and lifetime

- **Holders are counted:** the creator, each user mapping (its region holds one, also after `fork`), and each driver use
  that outlives a call, such as a job the GPU is running. The last `area_put` frees.
- **Process exit** deletes every area the process owns, after its address space is gone. An area a device still uses
  stays until that hold ends. Freeing memory under a running GPU job is the one thing this design must never do.
- `area_delete` twice is refused and counted. A deleted area that others hold takes no new mappings.
- **User mappings** use what `/dev/fb0` and shared anonymous memory use now (`file_ops.map_page`, `VMA_SHARED`): shared by
  `fork`, never swapped, never copied.
- A frame's own share count stops at 255 and then leaks the frame by design. An area mapped more often than that
  (one buffer, 255 processes) is refused at the mapping, with `KERR_NOSPC`.

### 2.6 Security

- Frames are zeroed at creation, always. There is no flag to skip it.
- Frames come through the same gate as a program's memory (`mem_alloc_user_pages`), so a program that makes buffer
  objects for ever gets `ENOMEM` and the kernel keeps its reserve.
- `area_map_user` never gives execute permission.
- Sizes and offsets come from `ioctl`s: the arithmetic is checked for wrapping in the pure part, with hostile host tests.

### 2.7 What can be seen

- A `KOBJ_AREA` in the registry (K1). Unlike a thread, an area that gets no id is refused: the registry is how leaks are
  found.
- KDL `areas` (id, name, owner, bytes, lock, cache, holders, mappings) and `area <id>` (its runs), one record a line. They
  finish K3.5.
- `/proc/meminfo` gets `Areas:`, beside `ContigTotal:` and `ContigFree:`.

### 2.8 How each row is verified

| Row | Evidence |
|---|---|
| K2.3 | **First the three measurements of §1.3 on the board**, with the alias standing in for the device: it goes past the caches as the GPU does, so the CPU can write one way, read the other, and compare bytes. The design changes if they disagree. Then host tests of the pure part |
| K2.4 | a program fragments memory page by page, then 4 MiB contiguous succeeds; without the pool it fails (the control) |
| K2.5 | map, `fork`, `munmap`, exit, cached and uncached, with the free-frame count back to its start |
| K2.6 | a pattern written cached and read through the alias, and the reverse, with and without the sync: without it, old bytes must show (the control) |
| K2.7 | `kill -9` of an owner, with and without a device hold |
| K2.8 | 10,000 cycles of mixed modes: nothing in `areas`, nothing in the free-frame count; the Go gate |

### 2.9 Decisions (Matt, 2026-12-19)

1. **`NO_LOCK` areas are not swapped** in this version (§2.2): **yes**.
2. **Memory reserved at boot** for contiguous areas and used for nothing else (§2.2): **yes, 64 MiB by default**, not the 32
   proposed; the display's buffers are the likely main user.
3. **`UNCACHED` is the SoC's alias** at `PA + 0x4_0000_0000` (§2.3): **yes, if the measurements of K2.3 agree**. They do (§1.4).
4. **Areas replace nothing that works**: NVMe, Ethernet and the framebuffer keep their own buffers (plan, K2): **yes**.

## 3. As built (2026-12-19, K2.3 to K2.8)

| Part | Where |
|---|---|
| The area, its modes, holders and syncs; no hardware in it | `kernel/src/core/area.{c,h}`, host test `kernel/test/area_test.c` |
| Frames, the pool, the kernel's mappings, KDL and `/proc/meminfo` | `kernel/src/kernel/areas.{c,h}` |
| A program's mapping: a file without a name that holds the area | `kernel/src/kernel/areafile.{c,h}`, `file_ops.map_area` |
| The alias address, and back to the frame | `mmu_uncached`, `mmu_frame_of` |
| Areas on request, for the tests | `kernel/src/kernel/testarea.{c,h}` (`minikern.testdev`), `tests/userland/areas` |

- **The kernel's mappings** of scattered or uncached areas lie in a window of 512 MiB (`AREA_MAP_BASE`), with an unmapped page
  after each. A cached area in one piece uses the kernel's ordinary map of memory.
- **Creating and syncing let the kernel lock go** every 64 pages. A driver must not rely on it being held across them.
- **At most 200 mappings of one area at a time**: a frame counts its holders in a byte. The next `mmap` gets `ENOSPC`.
- **An area that a process owns is deleted when it ends**, after its descriptors closed. What a device still holds stays,
  listed as `deleted=1`, until the driver lets go.
- **Two kinds of device, both tested on the board.**
  - *One that does not look in the caches*: the CPU stands in for it, going past them through the system port, which the GPU also
    uses. Without a sync it misses 63 of 64 writes; with one it sees all.
  - *A real bus master*: the SoC's DMA controller (`drivers/dmac_jh7110`, tests only) copies from one area to another. Cached areas
    come through whole, 6400 of 6400 lines, and also without syncs: it looks in L2. Of 64 lines it had written, 2 to 4 were
    in memory before `area_sync_for_cpu` and 64 after it; of 64 written past the caches it still read about 48 as they
    were. It cannot reach the alias itself: a copy with such an address never ends.
  - The GPU will be the first real master that does not look.

Measured on the board: 4 MiB contiguous, zeroed and flushed, in 7 ms on average. Results: `refs/minikern/2026-12-19-areas.txt`.
