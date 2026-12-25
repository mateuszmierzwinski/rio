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
