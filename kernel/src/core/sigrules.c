/* sigrules — see sigrules.h. */
#include "core/sigrules.h"

#include <stddef.h>

#define SIG_CHILD 17u
#define SIG_CONTINUE 18u
#define SIG_URGENT 23u
#define SIG_WINDOW 28u
#define NR_FUTEX 98u

bool sig_ignored_by_default(uint32_t signo) {
    return signo == SIG_CHILD || signo == SIG_CONTINUE || signo == SIG_URGENT || signo == SIG_WINDOW;
}

/* The calls that wait for data, a lock or a child: ioctl, flock, openat,
 * read, write, readv, writev, pread64, pwrite64, waitid, accept, connect,
 * sendto, recvfrom, sendmsg, recvmsg, accept4, wait4. */
static const uint16_t restarting[] = {29,  32,  56,  63,  64,  65,  66,  67,  68,
                                      95,  202, 203, 206, 207, 211, 212, 242, 260};

bool sig_call_restarts(uint64_t nr, bool has_timeout) {
    for (size_t i = 0; i < sizeof restarting / sizeof restarting[0]; i++) {
        if (restarting[i] == nr) {
            return true;
        }
    }
    return nr == NR_FUTEX && !has_timeout;
}
