#include <errno.h>

#include <pulse/def.h>
#include <pulse/error.h>

#include "internal.h"

static const char *const texts[PA_ERR_MAX] = {
    "OK", "Access denied", "Unknown command", "Invalid argument", "Entity exists", "No such entity",
    "Connection refused", "Protocol error", "Timeout", "No authentication key", "Internal error",
    "Connection terminated", "Entity killed", "Invalid server", "Module initialization failed", "Bad state",
    "No data", "Incompatible protocol version", "Too large", "Not supported", "Unknown error code",
    "No such extension", "Obsolete functionality", "Missing implementation", "Client forked",
    "Input/Output error", "Device or resource busy",
};

const char *pa_strerror(int error) {
    return error >= 0 && error < PA_ERR_MAX ? texts[error] : "Unknown error code";
}

int pulse_error_of_errno(int e) {
    return e == EACCES ? PA_ERR_ACCESS : e == EBUSY ? PA_ERR_BUSY : e == EINVAL ? PA_ERR_NOTSUPPORTED
                                                                                : PA_ERR_CONNECTIONREFUSED;
}
