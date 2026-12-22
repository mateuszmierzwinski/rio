/* RIO's libpulse (plan E3.4): see sample.h for what this is. */
#ifndef RIO_PULSE_VERSION_H
#define RIO_PULSE_VERSION_H

#ifdef __cplusplus
extern "C" {
#endif

/* The API level this library offers, as PulseAudio numbers it. */
#define pa_get_headers_version() ("17.0.0")
#define PA_API_VERSION 12
#define PA_PROTOCOL_VERSION 35
#define PA_MAJOR 17
#define PA_MINOR 0
#define PA_MICRO 0
#define PA_CHECK_VERSION(major, minor, micro)                                                                          \
    ((PA_MAJOR > (major)) || (PA_MAJOR == (major) && PA_MINOR > (minor)) ||                                           \
     (PA_MAJOR == (major) && PA_MINOR == (minor) && PA_MICRO >= (micro)))

const char *pa_get_library_version(void);

#ifdef __cplusplus
}
#endif

#endif
