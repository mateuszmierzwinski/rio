// RIO's defaults for Firefox, installed as browser/defaults/preferences/rio.js
// beside the program. Each line's reason is in docs/ui/firefox-port.md.

// The kernel never gives memory that is writable and executable at once.
pref("javascript.options.content_process_write_protect_code", true);
// Children are started by Firefox's small fork server, not by a fork of the
// parent: that fork copied the parent's page tables in one 50 ms hold of the
// kernel's lock, and a child of the server needs no exec.
pref("dom.ipc.forkserver.enable", true);
pref("network.http.http3.enable", false);
pref("layers.gpu-process.enabled", false);

pref("browser.shell.checkDefaultBrowser", false);
pref("browser.aboutwelcome.enabled", false);

// No telemetry: it reports nothing from here, and its bookkeeping costs the
// board minutes of disk writes at every start (the search categories alone
// are an 8.5 MB database filled 50 writes a second).
pref("datareporting.policy.dataSubmissionEnabled", false);
pref("datareporting.healthreport.uploadEnabled", false);
pref("toolkit.telemetry.enabled", false);
pref("toolkit.telemetry.unified", false);
pref("toolkit.telemetry.archive.enabled", false);
pref("app.shield.optoutstudies.enabled", false);
pref("browser.search.serpEventTelemetryCategorization.enabled", false);
pref("browser.search.serpEventTelemetryCategorization.regionEnabled", false);
pref("browser.newtabpage.activity-stream.feeds.telemetry", false);
pref("browser.newtabpage.activity-stream.telemetry", false);

// ── What this board cannot afford (2026-12-25; docs/ui/firefox-port.md,
// "Settings that cost less"). Four U74 cores draw every pixel and decode
// every frame themselves, and making a file costs the kernel a millisecond.

// Video: AV1 in software is the dearest codec there is; without it a site
// offers VP9, which libvpx decodes at a third of the cost. No decoder in
// hardware has a driver here, so nothing probes for one.
pref("media.av1.enabled", false);
pref("media.hardware-video-decoding.enabled", false);
pref("media.ffmpeg.vaapi.enabled", false);

// Painting: thirty frames a second, not sixty. In software the second
// thirty are never reached, only attempted.
pref("layout.frame_rate", 30);
pref("ui.prefersReducedMotion", 1);
pref("toolkit.cosmeticAnimations.enabled", false);
pref("general.smoothScroll", false);

// The cache in memory, not in thousands of small files: each file made and
// removed is a transaction of the filesystem. The board has 8 GiB.
pref("browser.cache.disk.enable", false);
pref("browser.cache.memory.enable", true);
pref("browser.cache.memory.capacity", 262144);

// The session written once a minute, not every fifteen seconds.
pref("browser.sessionstore.interval", 60000);

// The new tab page without what it fetches for somebody else: sponsored
// tiles and stories, each a request, an image and a repaint at every start.
pref("browser.newtabpage.activity-stream.showSponsored", false);
pref("browser.newtabpage.activity-stream.showSponsoredTopSites", false);
pref("browser.newtabpage.activity-stream.feeds.section.topstories", false);
pref("browser.newtabpage.activity-stream.feeds.system.topstories", false);
pref("extensions.pocket.enabled", false);

// Nothing fetched before it is asked for.
pref("network.prefetch-next", false);
pref("network.predictor.enabled", false);
pref("network.dns.disablePrefetch", true);
pref("network.http.speculative-parallel-limit", 0);
pref("browser.urlbar.speculativeConnect.enabled", false);
pref("browser.places.speculativeConnect.enabled", false);

// No accessibility engine: nothing on RIO asks it anything.
pref("accessibility.force_disabled", 1);

// JavaScript without the baseline interpreter, the tier between the plain
// interpreter and the baseline compiler. With it and the baseline compiler
// both on, YouTube's page stays half drawn and its player never gets a
// frame; with it off and both compilers on it plays every time (and so it
// does with the compilers off, at twice the processor time). The fault is in
// this build of Firefox 151 for riscv64, not in the kernel: the same binary
// does the same on Linux on this board, and Alpine's own build of the same
// source does not have it (docs/ui/firefox-port.md has what was ruled out).
pref("javascript.options.blinterp", false);
