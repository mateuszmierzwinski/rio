/* kmstiming — how the display card's flips went (plan E2.2), for /proc/kms.
 *
 * A program that draws at the display's rate commits its next picture when
 * it reads the last flip's event, and the controller takes the picture at a
 * vsync. Each link of that chain can cost a frame, and these say which:
 * how many vsyncs a flip waited, how long after its vsync the kernel saw it,
 * how soon the program read the event and committed again, where in the frame
 * the commits came, and how late the flip watcher's timed looks woke. Every
 * function runs under the kernel lock. */
#ifndef MINIKERN_KERNEL_KMSTIMING_H
#define MINIKERN_KERNEL_KMSTIMING_H

#include <stdint.h>

/* A flip seen taken, `waited` vsyncs after its commit (1 is on time), `seen_ns`
 * after the vsync that took it. */
void kmstiming_flip_taken(uint64_t waited, uint64_t seen_ns);

/* Its event queued, then read by the program. */
void kmstiming_event_queued(void);
void kmstiming_event_read(void);

/* A commit, `after_vsync_ns` after the last vsync (UINT64_MAX: no vsync yet). */
void kmstiming_commit(uint64_t after_vsync_ns);

/* An in-fence waited `ns`. */
void kmstiming_in_fence(uint64_t ns);

/* The watcher woke `late_ns` past the time it asked for. */
void kmstiming_watcher_woke(uint64_t late_ns);

/* The text for /proc/kms; the bytes written. */
uint32_t kmstiming_status(char *out, uint32_t room);

#endif
