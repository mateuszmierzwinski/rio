/* RIO's libpulse (plan E3.4): see sample.h for what this is. */
#ifndef RIO_PULSE_PROPLIST_H
#define RIO_PULSE_PROPLIST_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PA_PROP_MEDIA_NAME "media.name"
#define PA_PROP_MEDIA_TITLE "media.title"
#define PA_PROP_MEDIA_ARTIST "media.artist"
#define PA_PROP_MEDIA_ROLE "media.role"
#define PA_PROP_MEDIA_ICON_NAME "media.icon_name"
#define PA_PROP_APPLICATION_NAME "application.name"
#define PA_PROP_APPLICATION_ID "application.id"
#define PA_PROP_APPLICATION_VERSION "application.version"
#define PA_PROP_APPLICATION_ICON_NAME "application.icon_name"
#define PA_PROP_APPLICATION_PROCESS_ID "application.process.id"
#define PA_PROP_APPLICATION_PROCESS_BINARY "application.process.binary"
#define PA_PROP_APPLICATION_PROCESS_USER "application.process.user"
#define PA_PROP_APPLICATION_PROCESS_HOST "application.process.host"
#define PA_PROP_APPLICATION_PROCESS_MACHINE_ID "application.process.machine_id"
#define PA_PROP_APPLICATION_PROCESS_SESSION_ID "application.process.session_id"
#define PA_PROP_APPLICATION_LANGUAGE "application.language"
#define PA_PROP_DEVICE_STRING "device.string"
#define PA_PROP_DEVICE_DESCRIPTION "device.description"
#define PA_PROP_DEVICE_VENDOR_NAME "device.vendor.name"
#define PA_PROP_DEVICE_CLASS "device.class"
#define PA_PROP_DEVICE_FORM_FACTOR "device.form_factor"
#define PA_PROP_DEVICE_ICON_NAME "device.icon_name"
#define PA_PROP_FORMAT_SAMPLE_FORMAT "format.sample_format"
#define PA_PROP_FORMAT_RATE "format.rate"
#define PA_PROP_FORMAT_CHANNELS "format.channels"
#define PA_PROP_FORMAT_CHANNEL_MAP "format.channel_map"

typedef struct pa_proplist pa_proplist;

typedef enum pa_update_mode {
    PA_UPDATE_SET = 0,
    PA_UPDATE_MERGE = 1,
    PA_UPDATE_REPLACE = 2
} pa_update_mode_t;

pa_proplist *pa_proplist_new(void);
void pa_proplist_free(pa_proplist *p);
int pa_proplist_key_valid(const char *key);
int pa_proplist_sets(pa_proplist *p, const char *key, const char *value);
int pa_proplist_setp(pa_proplist *p, const char *pair);
int pa_proplist_setf(pa_proplist *p, const char *key, const char *format, ...)
    __attribute__((format(printf, 3, 4)));
int pa_proplist_set(pa_proplist *p, const char *key, const void *data, size_t nbytes);
/* The value, if it is text; NULL otherwise. Valid until the key changes. */
const char *pa_proplist_gets(const pa_proplist *p, const char *key);
int pa_proplist_get(const pa_proplist *p, const char *key, const void **data, size_t *nbytes);
void pa_proplist_update(pa_proplist *p, pa_update_mode_t mode, const pa_proplist *other);
int pa_proplist_unset(pa_proplist *p, const char *key);
int pa_proplist_contains(const pa_proplist *p, const char *key);
void pa_proplist_clear(pa_proplist *p);
pa_proplist *pa_proplist_copy(const pa_proplist *p);
unsigned pa_proplist_size(const pa_proplist *p);
int pa_proplist_isempty(const pa_proplist *p);
const char *pa_proplist_iterate(const pa_proplist *p, void **state);

#ifdef __cplusplus
}
#endif

#endif
