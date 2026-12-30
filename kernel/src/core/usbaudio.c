#include "core/usbaudio.h"

#include <stddef.h>

#include "core/errno.h"

#define DT_CONFIGURATION 2u
#define DT_INTERFACE 4u
#define DT_ENDPOINT 5u
#define DT_CS_INTERFACE 0x24u
#define DT_CS_ENDPOINT 0x25u
#define CLASS_AUDIO 1u
#define SUBCLASS_STREAMING 2u
#define AS_FORMAT_TYPE 2u /* the class-specific interface descriptor that says the format */
#define AS_GENERAL 1u
#define SUBCLASS_CONTROL 1u
#define AC_INPUT_TERMINAL 2u
#define AC_OUTPUT_TERMINAL 3u
#define AC_SELECTOR_UNIT 5u
#define AC_FEATURE_UNIT 6u
#define TERMINAL_IS_INPUT(type) (((type) & 0xff00u) == 0x0200u) /* microphones of every kind */
#define PATH_STEPS 6u
#define FORMAT_TYPE_I 1u  /* plain samples, a subframe a channel */
#define EP_ISOCHRONOUS 1u
#define EP_USAGE_FEEDBACK 1u /* bmAttributes bits 4-5: the endpoint tells the rate, it carries no sound */
#define EP_GENERAL 1u     /* the class-specific endpoint descriptor */

/* What the walk has gathered about the setting it is in. */
struct setting {
    bool streaming;  /* an AudioStreaming interface's setting other than 0 */
    bool format_fits;
    bool has_endpoint;
    struct usbaudio_stream s;
};

static uint32_t le24(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
}

/* FORMAT_TYPE: bFormatType, bNrChannels, bSubframeSize, bBitResolution,
 * bSamFreqType (0: a range of two, else that many rates), then the rates. */
static void take_format(struct setting *g, const uint8_t *d, uint32_t n) {
    uint32_t listed = n >= 8u ? d[7] : 0u, count = listed == 0 ? 2u : listed;
    if (n < 8u || d[3] != FORMAT_TYPE_I || 8u + count * 3u > n) {
        return;
    }
    g->s.channels = d[4];
    g->s.bits = d[6];
    g->s.any_rate_between = listed == 0;
    g->s.rates = 0;
    for (uint32_t i = 0; i < count && g->s.rates < USBAUDIO_RATES; i++) {
        g->s.rate[g->s.rates++] = le24(d + 8u + i * 3u);
    }
    g->format_fits = (d[4] == 1u || d[4] == 2u) && d[5] == 2u && d[6] == 16u;
}

static void take_endpoint(struct setting *g, const uint8_t *d, uint32_t n, bool recording) {
    bool in = n >= 7u && (d[2] & 0x80u) != 0;
    bool feedback = n >= 7u && ((d[3] >> 4) & 3u) == EP_USAGE_FEEDBACK;
    if (n < 7u || (d[3] & 3u) != EP_ISOCHRONOUS || in != recording || feedback) {
        return; /* a playing stream's feedback endpoint comes in too, three bytes at a time: it is no microphone */
    }
    g->s.endpoint = d[2];
    g->s.max_packet = (uint16_t)((d[4] | ((uint32_t)d[5] << 8)) & 0x7ffu);
    g->s.b_interval = d[6];
    g->has_endpoint = true;
}

/* One descriptor of the walk taken into the setting it belongs to. */
static void take(struct setting *g, const uint8_t *d, uint32_t n, bool recording) {
    if (d[1] == DT_INTERFACE && n >= 9u) {
        struct usbaudio_stream fresh = {.configuration = g->s.configuration, .interface = d[2], .setting = d[3]};
        g->streaming = d[5] == CLASS_AUDIO && d[6] == SUBCLASS_STREAMING && d[3] != 0;
        g->format_fits = g->has_endpoint = false;
        g->s = fresh;
    } else if (g->streaming && d[1] == DT_CS_INTERFACE && n >= 4u && d[2] == AS_GENERAL) {
        g->s.terminal = d[3]; /* bTerminalLink */
    } else if (g->streaming && d[1] == DT_CS_INTERFACE && n >= 3u && d[2] == AS_FORMAT_TYPE) {
        take_format(g, d, n);
    } else if (g->streaming && d[1] == DT_ENDPOINT) {
        take_endpoint(g, d, n, recording);
    } else if (g->streaming && d[1] == DT_CS_ENDPOINT && n >= 4u && d[2] == EP_GENERAL) {
        g->s.rate_is_set = (d[3] & 1u) != 0; /* bmAttributes bit 0: sampling frequency control */
    }
}

/* A setting that can be used: 16-bit samples on an isochronous endpoint of
 * the wanted direction, in stereo; one channel too when recording (a
 * headset's microphone, a webcam's), which the driver doubles. */
static bool complete(const struct setting *g, bool recording) {
    return g->streaming && g->format_fits && (g->s.channels == 2u || recording) && g->has_endpoint &&
           g->s.max_packet != 0 && g->s.rates != 0;
}

/* Whether the walk can stop at `g`: a setting in stereo is the one; a
 * one-channel setting is kept in `*spare` (the first such) and the walk
 * goes on, in case the device records in stereo too. */
static bool settles(const struct setting *g, bool recording, struct setting *spare) {
    if (!complete(g, recording)) {
        return false;
    }
    if (g->s.channels != 2u && !spare->streaming) {
        *spare = *g;
    }
    return g->s.channels == 2u;
}

int usbaudio_find(const uint8_t *bytes, uint32_t len, bool recording, struct usbaudio_stream *out) {
    struct setting g = {0}, spare = {0};
    uint32_t total = len >= 9u ? (uint32_t)bytes[2] | ((uint32_t)bytes[3] << 8) : 0u;
    if (len < 9u || bytes[0] < 9u || bytes[1] != DT_CONFIGURATION || total < 9u) {
        return KERR_INVAL;
    }
    total = total < len ? total : len;
    g.s.configuration = bytes[5];
    for (uint32_t at = bytes[0]; at + 2u <= total;) {
        uint32_t n = bytes[at];
        if (n < 2u || at + n > total) {
            break; /* a descriptor that says it is shorter than its header, or runs past the end */
        }
        if (bytes[at + 1u] == DT_INTERFACE && settles(&g, recording, &spare)) {
            break; /* the setting before this one was the one */
        }
        take(&g, bytes + at, n, recording);
        at += n;
    }
    if (!settles(&g, recording, &spare) && !spare.streaming) {
        return KERR_NOENT;
    }
    *out = complete(&g, recording) && g.s.channels == 2u ? g.s : spare.s;
    return KERR_OK;
}

bool usbaudio_takes(const struct usbaudio_stream *s, uint32_t rate) {
    if (s->any_rate_between) {
        return s->rates >= 2u && rate >= s->rate[0] && rate <= s->rate[1];
    }
    for (uint32_t i = 0; i < s->rates; i++) {
        if (s->rate[i] == rate) {
            return true;
        }
    }
    return false;
}

struct usbaudio_request usbaudio_set_rate(uint8_t endpoint, uint32_t rate) {
    return (struct usbaudio_request){.type = 0x22u, /* to the device, class, an endpoint */
                                     .request = 0x01u, /* SET_CUR */
                                     .value = 0x0100u, /* SAMPLING_FREQ_CONTROL */
                                     .index = endpoint,
                                     .length = 3u,
                                     .data = {(uint8_t)rate, (uint8_t)(rate >> 8), (uint8_t)(rate >> 16)}};
}

uint32_t usbaudio_packet_frames(uint32_t rate, uint32_t *carry) {
    uint32_t frames = rate / 1000u;
    *carry += rate % 1000u;
    if (*carry >= 1000u) {
        *carry -= 1000u;
        frames++;
    }
    return frames;
}

bool usbaudio_name(const uint8_t *bytes, uint32_t len, char out[USBAUDIO_NAME]) {
    uint32_t n = 0, end = 0, said = len >= 2u ? bytes[0] : 0u;
    out[0] = '\0';
    if (len < 4u || bytes[1] != 3u || said < 4u) {
        return false;
    }
    said = said < len ? said : len;
    for (uint32_t at = 2; at + 1u < said && n + 1u < USBAUDIO_NAME; at += 2u) {
        uint32_t unit = (uint32_t)bytes[at] | ((uint32_t)bytes[at + 1u] << 8);
        bool printable = unit > 0x20u && unit < 0x7fu;
        if (unit == 0 || (n == 0 && unit == ' ')) {
            if (unit == 0) {
                break; /* the name ended: a headset pads its string with zeros and says they belong to it */
            }
            continue; /* blanks before the name */
        }
        out[n++] = printable || unit == ' ' ? (char)unit : '?';
        end = printable ? n : end; /* blanks, and what cannot be shown, are cut from the end */
    }
    out[end] = '\0';
    return end != 0;
}

/* The class-specific descriptor of the control interface whose unit or
 * terminal id is `id`: NULL without one. `*interface` is that interface. */
static const uint8_t *entity(const uint8_t *bytes, uint32_t len, uint8_t id, uint8_t *interface) {
    bool control = false;
    for (uint32_t at = len >= 9u ? bytes[0] : len; at + 2u <= len;) {
        const uint8_t *d = bytes + at;
        uint32_t n = d[0];
        if (n < 2u || at + n > len) {
            break;
        }
        if (d[1] == DT_INTERFACE && n >= 9u) {
            control = d[5] == CLASS_AUDIO && d[6] == SUBCLASS_CONTROL;
            *interface = control ? d[2] : *interface;
        } else if (control && d[1] == DT_CS_INTERFACE && n >= 5u && d[2] >= AC_INPUT_TERMINAL && d[3] == id) {
            return d;
        }
        at += n;
    }
    return NULL;
}

/* A selector's input that is a microphone (1 and up), or its first; and that input's id in `*source`. */
static uint8_t microphone_pin(const uint8_t *bytes, uint32_t len, const uint8_t *selector, uint8_t *source) {
    uint32_t pins = selector[0] >= 6u ? selector[4] : 0u;
    uint8_t interface = 0;
    pins = pins + 5u <= selector[0] ? pins : 0u;
    for (uint32_t p = 0; p < pins; p++) {
        const uint8_t *in = entity(bytes, len, selector[5u + p], &interface);
        if (in != NULL && in[2] == AC_INPUT_TERMINAL && in[0] >= 6u && TERMINAL_IS_INPUT((uint32_t)in[4] | ((uint32_t)in[5] << 8))) {
            *source = selector[5u + p];
            return (uint8_t)(p + 1u);
        }
    }
    *source = pins != 0 ? selector[5] : 0u;
    return pins != 0 ? 1u : 0u;
}

uint32_t usbaudio_capture_controls(const uint8_t *bytes, uint32_t len, uint8_t terminal, uint8_t *interface,
                                   struct usbaudio_control out[USBAUDIO_CONTROLS]) {
    const uint8_t *d = entity(bytes, len, terminal, interface);
    uint8_t source = d != NULL && d[2] == AC_OUTPUT_TERMINAL && d[0] >= 8u ? d[7] : 0u;
    uint32_t n = 0;
    for (uint32_t step = 0; source != 0 && step < PATH_STEPS && n < USBAUDIO_CONTROLS; step++) {
        d = entity(bytes, len, source, interface);
        if (d != NULL && d[2] == AC_FEATURE_UNIT && d[0] >= 7u && d[5] != 0) {
            out[n++] = (struct usbaudio_control){.kind = USBAUDIO_FEATURE, .unit = d[3], .mute = (d[6] & 1u) != 0,
                                                 .volume = (d[6] & 2u) != 0};
            source = d[4];
        } else if (d != NULL && d[2] == AC_SELECTOR_UNIT) {
            out[n] = (struct usbaudio_control){.kind = USBAUDIO_SELECTOR, .unit = d[3]};
            out[n].pin = microphone_pin(bytes, len, d, &source);
            n += out[n].pin != 0 ? 1u : 0u;
        } else {
            break; /* an input terminal: the way's end; or something this does not follow */
        }
    }
    return n;
}
