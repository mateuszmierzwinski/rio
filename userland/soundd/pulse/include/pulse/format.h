/* RIO's libpulse (plan E3.4): see sample.h for what this is. */
#ifndef RIO_PULSE_FORMAT_H
#define RIO_PULSE_FORMAT_H

#include <pulse/channelmap.h>
#include <pulse/proplist.h>
#include <pulse/sample.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum pa_encoding {
    PA_ENCODING_ANY = 0,
    PA_ENCODING_PCM = 1,
    PA_ENCODING_AC3_IEC61937 = 2,
    PA_ENCODING_EAC3_IEC61937 = 3,
    PA_ENCODING_MPEG_IEC61937 = 4,
    PA_ENCODING_DTS_IEC61937 = 5,
    PA_ENCODING_MPEG2_AAC_IEC61937 = 6,
    PA_ENCODING_TRUEHD_IEC61937 = 7,
    PA_ENCODING_DTSHD_IEC61937 = 8,
    PA_ENCODING_MAX = 9,
    PA_ENCODING_INVALID = -1
} pa_encoding_t;

typedef struct pa_format_info {
    pa_encoding_t encoding;
    pa_proplist *plist;
} pa_format_info;

pa_format_info *pa_format_info_new(void);
pa_format_info *pa_format_info_copy(const pa_format_info *src);
void pa_format_info_free(pa_format_info *f);
int pa_format_info_valid(const pa_format_info *f);
int pa_format_info_is_pcm(const pa_format_info *f);
const char *pa_encoding_to_string(pa_encoding_t e);
void pa_format_info_set_sample_format(pa_format_info *f, pa_sample_format_t sf);
void pa_format_info_set_rate(pa_format_info *f, int rate);
void pa_format_info_set_channels(pa_format_info *f, int channels);
void pa_format_info_set_channel_map(pa_format_info *f, const pa_channel_map *map);
/* The PCM sample spec (and map) the format carries; 0, or a negative PA error. */
int pa_format_info_to_sample_spec(const pa_format_info *f, pa_sample_spec *ss, pa_channel_map *map);

#ifdef __cplusplus
}
#endif

#endif
