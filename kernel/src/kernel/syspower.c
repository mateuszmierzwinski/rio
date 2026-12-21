#include "kernel/syspower.h"

#include <stdbool.h>
#include <stddef.h>

#include "core/console.h"
#include "core/errno.h"
#include "kernel/hibernate.h"
#include "kernel/procfs.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"
#include "lib/kfmt.h"

#define IMAGE_PATH "/hibernate"

static const char *const mode_names[] = {"test", "shutdown", "reboot"};
static const enum hib_after mode_values[] = {HIB_AFTER_TEST, HIB_AFTER_SHUTDOWN, HIB_AFTER_REBOOT};
#define MODES (sizeof mode_names / sizeof mode_names[0])

static uint32_t chosen = 1u; /* shutdown, as on Linux's "platform"-less machines */

/* The one request in progress. */
struct power_request {
    bool busy;
    bool done;
    int result;
};

static struct power_request request;

/* Whether `text` (n bytes, a trailing newline or spaces allowed) is `word`. */
static bool says(const char *text, uint32_t n, const char *word) {
    uint32_t i = 0;
    while (word[i] != '\0' && i < n && text[i] == word[i]) {
        i++;
    }
    if (word[i] != '\0') {
        return false;
    }
    for (; i < n; i++) {
        if (text[i] != '\n' && text[i] != ' ' && text[i] != '\0') {
            return false;
        }
    }
    return true;
}

static uint32_t state_file(char *out, uint32_t room) {
    size_t n = kfmt_snprintf(out, room, "disk\n");
    return n < room ? (uint32_t)n : 0u;
}

static uint32_t disk_file(char *out, uint32_t room) {
    uint32_t at = 0;
    for (uint32_t i = 0; i < MODES && at < room; i++) {
        size_t n = kfmt_snprintf(out + at, room - at, i == chosen ? "%s[%s]" : "%s%s",
                                 i == 0u ? "" : " ", mode_names[i]);
        at += n < room - at ? (uint32_t)n : room - at;
    }
    if (at < room) {
        out[at++] = '\n';
    }
    return at;
}

static int32_t disk_write(const char *text, uint32_t n) {
    if (uspace_euid() != 0u) {
        return KERR_PERM;
    }
    for (uint32_t i = 0; i < MODES; i++) {
        if (says(text, n, mode_names[i])) {
            chosen = i;
            return (int32_t)n;
        }
    }
    return KERR_INVAL;
}

static void hibernate_on_request(void *arg) {
    (void)arg;
    request.result = hibernate(IMAGE_PATH, mode_values[chosen]);
    request.done = true;
    (void)sched_wake_on(&request, 1u);
}

/* Hibernates in a thread of its own and waits for it, holding nothing. */
static int32_t state_write(const char *text, uint32_t n) {
    if (uspace_euid() != 0u) {
        return KERR_PERM;
    }
    if (!says(text, n, "disk")) {
        return KERR_INVAL;
    }
    if (request.busy) {
        return KERR_BUSY;
    }
    request = (struct power_request){.busy = true};
    if (sched_start_kernel_thread("hibernate", hibernate_on_request, NULL, 0) != KERR_OK) {
        request.busy = false;
        return KERR_NOMEM;
    }
    while (!request.done) {
        (void)sched_wait_on(&request, 0);
    }
    request.busy = false;
    return request.result == KERR_OK ? (int32_t)n : request.result;
}

void syspower_install(void) {
    if (procfs_add("/sys/power/state", state_file) != KERR_OK ||
        procfs_add("/sys/power/disk", disk_file) != KERR_OK ||
        procfs_add_writer("/sys/power/state", state_write) != KERR_OK ||
        procfs_add_writer("/sys/power/disk", disk_write) != KERR_OK) {
        kprintf("syspower: /sys/power could not be registered\n");
    }
}
