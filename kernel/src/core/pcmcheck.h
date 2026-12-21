/* pcmcheck — what /dev/pcm0 accepts from a program, as pure checks (plan
 * E3.1): the ring's shape, a rate the hardware's divider gives, and an offset
 * inside the ring. Kept apart from the device so that they can be attacked on
 * the host (test/cve/pcmcheck_cve_test.c). */
#ifndef MINIKERN_CORE_PCMCHECK_H
#define MINIKERN_CORE_PCMCHECK_H

#include <stdbool.h>
#include <stdint.h>

#define PCMCHECK_PERIOD_FRAMES_MIN 64u
#define PCMCHECK_PERIOD_FRAMES_MAX 8192u
#define PCMCHECK_PERIODS_MIN 2u
#define PCMCHECK_PERIODS_MAX 16u
#define PCMCHECK_FRAME_BYTES 4u /* signed 16-bit stereo */

/* Periods of `period_frames` frames, `periods` of them: within the bounds,
 * which keep the ring under 512 KiB and its arithmetic far from overflow. */
bool pcmcheck_shape_fits(uint32_t period_frames, uint32_t periods);

/* The ring's bytes for a shape that fits; 0 for one that does not. */
uint64_t pcmcheck_ring_bytes(uint32_t period_frames, uint32_t periods);

/* The divider (1..max) that makes `rate` frames a second of a clock at
 * `clock_hz` with `counts` clock ticks a frame, when one gives it within
 * 0.1%: true and *divider. False for a rate of 0, one no divider reaches, or
 * one that would need a divider past `max`. */
bool pcmcheck_divider_for(uint64_t clock_hz, uint32_t counts, uint32_t rate, uint32_t max,
                          uint32_t *divider);

/* Whether a mapping at `offset` lies in a ring of `ring_bytes`: what keeps
 * everything past it (the DMA controller's list among it) out of reach. */
bool pcmcheck_offset_in_ring(uint64_t offset, uint64_t ring_bytes);

#endif
