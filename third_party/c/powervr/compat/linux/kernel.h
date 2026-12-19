/* Linux's small macros, as far as the files beside this directory use them. */
#ifndef RIO_COMPAT_LINUX_KERNEL_H
#define RIO_COMPAT_LINUX_KERNEL_H

#include "linux/bits.h"
#include "linux/types.h"

#ifndef static_assert
#define static_assert _Static_assert
#endif

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define BUILD_BUG_ON(wrong) _Static_assert(!(wrong), #wrong)
#define min(a, b) ((a) < (b) ? (a) : (b))
#define sizeof_field(type, member) sizeof(((type *)0)->member)
#define flex_array_size(p, member, count) ((count) * sizeof((p)->member[0]))
#define ALIGN(x, a) (((x) + ((a) - 1)) & ~((__typeof__(x))(a) - 1))

#endif
