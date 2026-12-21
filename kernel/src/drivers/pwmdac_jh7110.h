/* pwmdac_jh7110 — the JH7110's PWM-DAC: the VisionFive 2's own 3.5 mm jack
 * (plan E3.1).
 *
 * Two PWM outputs (GPIO 33 left, 34 right) through the board's RC filters, no
 * codec. A sample is 8 bits of PWM, 256 core-clock counts, so the rate is the
 * core clock / (256 x (CNT_N + 1)): 12.288 MHz gives 48 kHz. Data is a FIFO
 * of 32-bit words, each a stereo pair of signed 16-bit samples (left low).
 * Register names and fields from StarFive's public TRM page; the settings
 * Linux uses observed on the oracle (refs/audio/2026-12-21-pwmdac-oracle.txt).
 * No code is Linux's, whose driver is GPL-2.0.
 *
 * Fed by the CPU here, for the self-test; playback proper is DMA (request 22),
 * to come. */
#ifndef MINIKERN_DRIVERS_PWMDAC_JH7110_H
#define MINIKERN_DRIVERS_PWMDAC_JH7110_H

#include <stdbool.h>
#include <stdint.h>

#include "core/fdt.h"

/* Clocks, reset, registers, pins, the core clock at 12.288 MHz; stopped.
 * KERR_NOENT without the node, KERR_RANGE when the core clock cannot be made
 * from the audio root. */
int pwmdac_jh7110_init(const struct fdt *fdt, const char *path);

/* The rate CNT_N gives (frames a second), from the core clock as set. */
uint32_t pwmdac_jh7110_rate(uint32_t cnt_n);

/* The CNT_N for a rate, when one gives it within 0.1%: false otherwise (the
 * rates are the core clock's 48 kHz divided by 1 to 512). */
bool pwmdac_jh7110_cnt_n_for(uint32_t rate, uint32_t *cnt_n);

/* Starts at the rate CNT_N gives (0: 48 kHz), signed samples, centre-aligned. */
int pwmdac_jh7110_start(uint32_t cnt_n);
void pwmdac_jh7110_stop(void);

/* The FIFO's state, and one stereo pair into it (left in the low half). */
bool pwmdac_jh7110_full(void);
bool pwmdac_jh7110_empty(void);
void pwmdac_jh7110_put(uint32_t pair);

/* For DMA: the FIFO's bus address (0 before init), and the controller's
 * request line from the node's `dmas` (0 when it names none). */
phys_t pwmdac_jh7110_fifo(void);
uint32_t pwmdac_jh7110_request(void);

/* CTRL as it reads now, and the core clock's divider register: what is
 * compared with Linux's on the oracle. 0 before init. */
uint32_t pwmdac_jh7110_ctrl(void);
uint32_t pwmdac_jh7110_core_clock_word(void);

/* The core clock as set, in Hz; 0 before init. */
uint64_t pwmdac_jh7110_core_hz(void);

#endif
