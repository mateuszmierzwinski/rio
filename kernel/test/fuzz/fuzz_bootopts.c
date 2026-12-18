/* `/boot/cmdline.txt`, fuzzed. Anyone who can write the boot partition
 * writes this file, and it is read before the root is mounted. Beyond not
 * crashing, the merge must keep its promises (bootopts.h), checked here so
 * that a violation is a crash the fuzzer keeps: the firmware's line comes
 * first and unchanged, the result is terminated within the room, and every
 * word added is a `minikern.` option made only of printable ASCII. */
#include <stdlib.h>
#include <string.h>

#include "core/bootopts.h"
#include "core/errno.h"
#include "fuzz.h"

static const char base[] = "console=sbi minikern.disk=nvme minikern.init=1";

static void must(int ok) {
    if (!ok) {
        abort();
    }
}

/* Every word after the firmware's: ours, printable, no blanks inside. */
static void check_added(const char *added) {
    size_t i = 0;
    while (added[i] != '\0') {
        must(added[i] == ' ');
        i++;
        must(strncmp(added + i, BOOTOPTS_PREFIX, 9) == 0);
        while (added[i] != '\0' && added[i] != ' ') {
            must(added[i] > 0x20 && added[i] < 0x7f);
            i++;
        }
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    static char out[sizeof base + BOOTOPTS_FILE_MAX + 2u];
    size_t room = size > 0 ? sizeof out - data[0] % 64u : sizeof out; /* tight rooms too */
    int rc = bootopts_merge(base, data, size, out, room, NULL, NULL);
    must(strnlen(out, room) < room);
    must(strncmp(out, base, sizeof base - 1u) == 0);
    if (rc == KERR_OK) {
        check_added(out + sizeof base - 1u);
    } else {
        must(strcmp(out, base) == 0);
    }
    return 0;
}
