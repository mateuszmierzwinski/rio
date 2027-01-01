# Firefox on the JH7110: where the time goes, piece by piece, and what to do about each

Matt, 2027-01-01: "dismount firefox into pieces... look at every single spot to optimize it to this SoC...
even if this involves rewriting couple libraries FF is using." This is that list. Every row says what was
measured, not what is supposed. The evidence and the tools are in `docs/kernel/cost-of-services.md`; the
port itself is `docs/ui/firefox-port.md`.

## The one number that decides the order

The same Firefox binary, headless, same profile, same board: **2.5 s to its first navigation under Linux,
7.6 s under RIO as it was, 6.6 s after 2027-01-01's kernel fixes.** In RIO's window on the GPU: 11.35 s
before, 9.95 s after the kernel fixes, 9.24 s with the allocator preloaded. So of a windowed start today, about 2.5 s is what Firefox costs on this processor, about
4 s is this kernel, and about 3.3 s is the GPU path.

## The pieces

| Piece | Share of a windowed start | What was measured | What to do | State |
|---|---|---|---|---|
| **The kernel's one lock** | about 4 s | held 6 s and waited for 7 s in one start; spread over `mmap`, `open`, `read`, page faults, the timer | take the commonest work out from under it: file page faults (190,000 a start still take it), reads of cached pages, `mmap`/`munmap`/`mprotect` under the address space's own lock (plan K4.3, steps 4c to 4e) | next; weeks |
| The kernel's per-call and per-fault costs | was about 1 s | a do-nothing call 7.4 us, a fault 13.5 us, against Linux's 0.2 and 5.7 | done 2027-01-01: the clock from the cycle counter, the plain return, a page fault fencing one page, an idle hart waking without the lock | done: 3.2 us, 5.3 us |
| The kernel's file services | under 0.5 s of a start | `pread` 53 us, `open` 133 us, `stat` 75 us against 2.6, 5 and 3 | done in part (12, 70, 40 us). Left: one pass of path resolution from the kept names; a mapped file's layout kept between mappings | part done |
| **Shaders compiled at every start** (Mesa's PowerVR Vulkan driver) | about 2 s of the GPU path's 3.3 s | the render thread spends 1,800 of its 2,970 samples in `libvulkan_powervr_mesa.so`: NIR's optimisation passes (`nir_opt_*`, `nir_algebraic`, `match_expression`) and the PowerVR compiler's register allocation (`pco_ra_func`, `ra_allocate`, `pco_opt`). Built `-O3`, so it is the work, not the build | a disk cache of compiled shaders in the driver: it takes a `vk_pipeline_cache` and does not use it. Key a stage's compiled binary and its `pco_data` by the hash of its NIR and of the state that shapes it; Zink already saves what a driver's pipeline cache gives it. This is the library to rewrite first | not started; days |
| The GPU context made twice | part of the remaining 1.3 s | every log has "Failed to create EGLConfig for WebRender" at 1.9 s and then a second start of the Vulkan driver | find which attribute the first request asks for that surfaceless EGL on Zink lacks (`GLContextProviderEGL.cpp:246`), and ask right the first time | not started; hours |
| GPU requests a frame | not in the start; in every frame after | 85 DRM requests a frame, 67 of them making, moving and destroying sync objects; `ioctl` 307 us each on this kernel | with the lock work the cost of each falls; Mesa's Vulkan runtime could keep its fences | not started |
| **The C library's allocator** (musl's) under Firefox | about 1.2 s when measured before the kernel fixes | 14% of the main process's samples are the allocator and its `mmap`/`munmap`/`mprotect`/`mremap` calls (100,000 mapping calls a start) | Firefox's own jemalloc is switched off in our build (`--disable-jemalloc`, as Alpine does for musl). Either build with it on and fix what breaks on musl, or ship mimalloc beside Firefox and preload it from the launcher | shipped 2027-01-01 as a preload: `rio-firefox` loads `/opt/rio/firefox/libmimalloc.so` when it is there (9.24 s against 9.95 s to navigation, three windowed starts each on a clean profile; the kernel's time 30 s against 34 s). Building with jemalloc on is still open |
| Firefox's own start-up work | about 2.5 s (Linux's figure) | flat: no function of `libxul` over 1% of the main thread; 11% in generated code | build for this core (`-mcpu=sifive-u74`: it has Zba and Zbb, the build uses neither), link-time optimisation, and a profile-guided build (Mozilla's own builds are; ours is not). Not measured here: other ports report 10 to 25% | not started; each is a rebuild of hours on the workstation |
| Ten processes for one page | not measured apart | a start makes ten Firefox processes, each loading and relocating a 240 MB library (`do_relocs` is 700 samples) | one content process and no spare one gave 12.7 s against 13.3 s when tried on the old kernel: small | tried |
| The profile's services at start | nothing | thirty preferences off: no change | none | tried |
| Keeping Firefox running | the whole start | a simple page loads in 0.25 to 0.5 s once it runs | start it with the desktop, or keep it when its last window closes: Matt's decision (plan E4.16) | waits for his word |
| A film | not the start | decoded by the video unit, 28.7 of 30 frames shown once settled; one in four late during the first minute | follows from the rows above: the first minute is the start still going on | measured 2027-01-01 |

## Not yet measured, and it is what Matt sees

A real start on the new-tab page with his own profile, and a YouTube watch page from the click to the first
frame. The figures above are from a bare page read from the disk, so that nothing but Firefox and RIO is in
them; the network, YouTube's script and a full profile come on top. That measurement is the next thing to
take, with the sampling profiler on each process, before more is built.
