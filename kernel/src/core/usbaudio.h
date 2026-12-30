/* usbaudio — the USB audio class (version 1.0) as bytes: where a device's
 * playback or recording stream is in its configuration, and what is sent to
 * set it going (plan K10.2).
 *
 * A sound device has an AudioControl interface and one AudioStreaming
 * interface a direction, each with alternate settings: 0 carries nothing,
 * the others one format each (channels, bits a sample, rates) over one
 * isochronous endpoint. Here the setting is chosen that carries signed
 * 16-bit stereo, which is what the sound server's ring holds.
 *
 * Pure: the driver (kernel/usbaudio.c) reads the descriptor and sends what
 * this builds. A device's descriptors are untrusted input: every length is
 * checked before it is believed. */
#ifndef MINIKERN_CORE_USBAUDIO_H
#define MINIKERN_CORE_USBAUDIO_H

#include <stdbool.h>
#include <stdint.h>

#define USBAUDIO_RATES 8u

/* One direction's stream. */
struct usbaudio_stream {
    uint8_t configuration; /* bConfigurationValue */
    uint8_t interface;     /* the AudioStreaming interface */
    uint8_t setting;       /* its alternate setting that carries the format */
    uint8_t endpoint;      /* the isochronous endpoint's address */
    uint16_t max_packet;
    uint8_t b_interval;
    uint8_t channels;
    uint8_t bits;
    bool rate_is_set;      /* the endpoint takes a sampling-frequency request */
    uint32_t rate[USBAUDIO_RATES]; /* the rates it lists; for a range, its two ends */
    uint8_t rates;
    bool any_rate_between; /* `rate` is a range (lowest, highest) */
    uint8_t terminal;      /* the terminal of the control interface this stream is linked to */
};

/* The stream of a configuration descriptor that plays (`recording` false)
 * or records, as signed 16-bit PCM: the first setting of two channels; when
 * recording and there is none, the first of one channel (`channels` says
 * which). KERR_NOENT when the device has none, KERR_INVAL for bytes that
 * are not a configuration. */
int usbaudio_find(const uint8_t *bytes, uint32_t len, bool recording, struct usbaudio_stream *out);

/* Whether the stream takes `rate` frames a second. */
bool usbaudio_takes(const struct usbaudio_stream *s, uint32_t rate);

/* The request that sets an endpoint's sampling frequency (SET_CUR,
 * SAMPLING_FREQ_CONTROL), as the eight bytes of a setup packet's fields and
 * its three bytes of data. */
struct usbaudio_request {
    uint8_t type, request;
    uint16_t value, index, length;
    uint8_t data[3];
};
struct usbaudio_request usbaudio_set_rate(uint8_t endpoint, uint32_t rate);

/* How many frames go in the next packet when one is sent each millisecond:
 * rate / 1000, with the remainder carried in `*carry` (start it at 0) so
 * that 44,100 a second is nine packets of 44 and one of 45. */
uint32_t usbaudio_packet_frames(uint32_t rate, uint32_t *carry);

/* **What stands between a microphone and its stream** (USB Audio 1.0, 4.3.2):
 * the units of the device's control interface on the way from the stream's
 * terminal back to an input. A selector unit chooses one of several inputs
 * and a feature unit may mute it or set its level, and a device may start
 * with the microphone not chosen or silent: one recorded nothing but zeros
 * until it was told (a C-Media sound device, 2026-12-29). */
#define USBAUDIO_CONTROLS 4u
#define USBAUDIO_SELECTOR 1u
#define USBAUDIO_FEATURE 2u

struct usbaudio_control {
    uint8_t kind;   /* USBAUDIO_SELECTOR or USBAUDIO_FEATURE */
    uint8_t unit;
    uint8_t pin;    /* a selector's input to choose (1 and up): the microphone's, or the first */
    bool mute, volume; /* a feature unit's master controls that exist */
};

/* The controls on the way from terminal `terminal` back to its input, the
 * nearest first; how many, at most USBAUDIO_CONTROLS. `*interface` is the
 * control interface they are asked of. 0 for bytes with no such path. */
uint32_t usbaudio_capture_controls(const uint8_t *bytes, uint32_t len, uint8_t terminal, uint8_t *interface,
                                   struct usbaudio_control out[USBAUDIO_CONTROLS]);

#define USBAUDIO_NAME 48u

/* A device's own name from its product string descriptor (USB 2.0, 9.6.7:
 * a length, the type 3, then UTF-16 little-endian): the printable ASCII of
 * it into `out`, anything else as '?', blanks at the ends cut. False, and
 * `out` empty, for bytes that are no string descriptor or hold nothing
 * printable. */
bool usbaudio_name(const uint8_t *bytes, uint32_t len, char out[USBAUDIO_NAME]);

#endif
