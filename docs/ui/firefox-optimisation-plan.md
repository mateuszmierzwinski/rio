# Firefox on the JH7110: where the time goes, piece by piece, and what to do about each

Matt, 2027-01-01: "dismount firefox into pieces... look at every single spot to optimize it to this SoC...
even if this involves rewriting couple libraries FF is using." This is that list. Every row says what was
measured, not what is supposed. The evidence and the tools are in `docs/kernel/cost-of-services.md`; the
port itself is `docs/ui/firefox-port.md`.

## The one number that decides the order

The same Firefox binary, headless, same profile, same board: **2.5 s to its first navigation under Linux,
7.6 s under RIO as it was, 6.6 s after 2027-01-01's kernel fixes.** In RIO's window on the GPU: 11.35 s
before, 9.95 s after the kernel fixes, 9.24 s with the allocator preloaded, 8.0 s with the shader cache, 7.75 s with a file's pages
given without the kernel lock. So of a windowed start today, about 2.5 s is what Firefox costs on this processor, about
4 s is this kernel, and about 3.3 s is the GPU path.

## The pieces

| Piece | Share of a windowed start | What was measured | What to do | State |
|---|---|---|---|---|
| **The kernel's one lock** | about 4 s | held 6 s and waited for 7 s in one start; spread over `mmap`, `open`, `read`, page faults, the timer | take the commonest work out from under it: file page faults (190,000 a start still take it), reads of cached pages, `mmap`/`munmap`/`mprotect` under the address space's own lock (plan K4.3, steps 4c to 4e) | next; weeks |
| The kernel's per-call and per-fault costs | was about 1 s | a do-nothing call 7.4 us, a fault 13.5 us, against Linux's 0.2 and 5.7 | done 2027-01-01: the clock from the cycle counter, the plain return, a page fault fencing one page, an idle hart waking without the lock | done: 3.2 us, 5.3 us |
| The kernel's file services | under 0.5 s of a start | `pread` 53 us, `open` 133 us, `stat` 75 us against 2.6, 5 and 3 | done in part (12, 70, 40 us). Left: one pass of path resolution from the kept names; a mapped file's layout kept between mappings | part done |
| **Shaders compiled at every start** (Mesa's PowerVR Vulkan driver) | about 2 s of the GPU path's 3.3 s | the render thread spends 1,800 of its 2,970 samples in `libvulkan_powervr_mesa.so`: NIR's optimisation passes (`nir_opt_*`, `nir_algebraic`, `match_expression`) and the PowerVR compiler's register allocation (`pco_ra_func`, `ra_allocate`, `pco_opt`). Built `-O3`, so it is the work, not the build | a disk cache of compiled shaders in the driver: it takes a `vk_pipeline_cache` and does not use it. Key a stage's compiled binary and its `pco_data` by the hash of its NIR and of the state that shapes it; Zink already saves what a driver's pipeline cache gives it. This is the library to rewrite first | **done 2027-01-01**: `patches/mesa/26.3.2/0014`, a compiled-shaders object in the pipeline cache, kept by Mesa's disk cache and by Zink's saved cache data. **8.0 s to navigation with it, 9.1 s without** (`PVR_SHADER_CACHE=0`), same picture (`docs/gpu/mesa-on-rio.md`). Pipelines made with a render pass (the desktop's own) are not cached yet |
| The GPU context made twice | nothing measurable | every log has "Failed to create EGLConfig for WebRender" and then a second start of the Vulkan driver: Firefox asks for desktop OpenGL and for OpenGL ES in turn (`GLContextEGLFactory::Create`) | tried 2027-01-01: `gfx.egl.prefer-gles.enabled` turns the order round and one request still fails; 8.97 s to navigation either way, three starts each. The failed request costs too little to see | tried |
| GPU requests a frame | not in the start; in every frame after | 85 DRM requests a frame, 67 of them making, moving and destroying sync objects; `ioctl` 307 us each on this kernel | with the lock work the cost of each falls; Mesa's Vulkan runtime could keep its fences | not started |
| **The C library's allocator** (musl's) under Firefox | about 1.2 s when measured before the kernel fixes | 14% of the main process's samples are the allocator and its `mmap`/`munmap`/`mprotect`/`mremap` calls (100,000 mapping calls a start) | Firefox's own jemalloc is switched off in our build (`--disable-jemalloc`, as Alpine does for musl). Either build with it on and fix what breaks on musl, or ship mimalloc beside Firefox and preload it from the launcher | shipped 2027-01-01 as a preload: `rio-firefox` loads `/opt/rio/firefox/libmimalloc.so` when it is there (9.24 s against 9.95 s to navigation, three windowed starts each on a clean profile; the kernel's time 30 s against 34 s). Building with jemalloc on is still open |
| Firefox's own start-up work | about 2.5 s (Linux's figure) | flat: no function of `libxul` over 1% of the main thread; 11% in generated code | build for this core (`-mcpu=sifive-u74`: it has Zba and Zbb, the build uses neither), link-time optimisation, and a profile-guided build (Mozilla's own builds are; ours is not). Not measured here: other ports report 10 to 25% | not started; each is a rebuild of hours on the workstation |
| Ten processes for one page | not measured apart | a start makes ten Firefox processes, each loading and relocating a 240 MB library (`do_relocs` is 700 samples) | one content process and no spare one gave 12.7 s against 13.3 s when tried on the old kernel: small | tried |
| The profile's services at start | nothing | thirty preferences off: no change | none | tried |
| Keeping Firefox running | the whole start | a simple page loads in 0.25 to 0.5 s once it runs | start it with the desktop, or keep it when its last window closes: Matt's decision (plan E4.16) | waits for his word |
| A film | not the start | decoded by the video unit, 28.7 of 30 frames shown once settled; one in four late during the first minute | follows from the rows above: the first minute is the start still going on | measured 2027-01-01 |

## The real case: a YouTube watch page from the launch (2027-01-01)

`rio-firefox https://www.youtube.com/watch?v=...` with a profile that has been there before, in RIO's window on
the GPU, mimalloc preloaded, the day's kernel: **the video unit decodes its first frame 29 to 30 s after the
launch** (three runs), and then plays at its rate (33 frames a second counted). For those 30 s all four harts
are busy: Firefox's main process has 70 hart-seconds of samples and the page's process 29.

| Where the 30 s go (sampling profile, all harts) | Share |
|---|---|
| Firefox's library | 28% |
| the kernel's time (samples on the instruction after a system call) | 22% |
| idle, or in the kernel with interrupts on | 16% |
| generated code (the JIT's) | 11% |
| other libraries (the GPU driver's shader compiler, mostly) | 8% |
| copying and strings in the C library | 5% |

**In the page's process, 37% of Firefox's own time is JavaScript being parsed and compiled to bytecode**
(`js::frontend`: the tokenizer, `NameResolver`, the constant folder, `BytecodeEmitter`), 11% the JIT compiling,
3% the collector, and 1.4% the interpreter running anything. YouTube sends megabytes of script and this
processor parses it again at every load. Firefox keeps a bytecode cache beside the HTTP cache for this, and by
default fills it only for scripts seen several times in three days
(`dom.script_loader.bytecode_cache.strategy`).

In the main process: a second of SHA-256 (`sha2::sha256::compress256`, 1,078 samples: the certificate
revocation store's filters, below; the chip's hash engine does it three times as fast and no program can reach
it yet), Snappy and
Brotli, the collector, and a third of its time in the kernel.

| Piece (added to the table above) | What to do |
|---|---|
| JavaScript parsed at every load | **tried: the bytecode cache set to eager (`strategy` -1) in the test profile: 29, 28 and 29 s to the first frame where it was 29 and 30.** No gain to speak of, so most of what is parsed is not what that cache keeps (scripts written into the page, or made by `eval`). Next: count which scripts are parsed and how large (`MOZ_LOG=ScriptLoader:4`), try parsing off the main thread held back for big scripts, and measure the parser itself built for this core |
| SHA-256 in the main process at start: **the caller is the certificate revocation store** | found 2027-01-01 with the profiler: 955 samples on two background threads whose other functions are `clubcard_crlite::CRLiteClubcard::from_bytes`, `cert_storage::SecurityState::open_db` and bincode's deserialiser. It hashes its CRLite filters as it opens them. Not switched off (`security.pki.crlite_mode` 0 would): it is what says a certificate was revoked. It is a second of processor on threads beside the start, on a machine whose four harts are all busy then. What would make it cheap: the chip's hash engine reachable by programs (73 MiB a second against 24), which needs a device file and a change in the `sha2` crate's use there |

