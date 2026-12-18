/* The machine's name, as uname(2)'s nodename reports it and sethostname(2)
 * changes it. One name for the machine: there is one UTS namespace. */
#ifndef MINIKERN_CORE_UTSNAME_H
#define MINIKERN_CORE_UTSNAME_H

#include <stdint.h>

/* The longest name, as Linux's __NEW_UTS_LEN: 64 bytes, without the NUL. */
#define UTS_NAME_MAX 64u

/* The current name, NUL-terminated ("quokka" until one is set). */
const char *utsname_host(void);

/* Sets the name from len bytes: KERR_INVAL for a length over UTS_NAME_MAX
 * or a NUL inside it, as Linux refuses; an empty name is allowed. */
int utsname_set_host(const char *name, uint32_t len);

#endif
