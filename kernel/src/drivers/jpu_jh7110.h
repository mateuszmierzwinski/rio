/* jpu_jh7110 — the JH7110's JPEG unit (a Chips&Media CODAJ12): its power,
 * clocks and resets, and its registers (plan K10.12). RIO's own, written
 * from StarFive's device tree and from reading the vendor's published
 * sources; none of either is copied. What the registers are told for a
 * picture is kernel/jpudev.c's, from core/jpuplan. */
#ifndef MINIKERN_DRIVERS_JPU_JH7110_H
#define MINIKERN_DRIVERS_JPU_JH7110_H

#include <stdbool.h>
#include <stdint.h>

#include "core/fdt.h"

#define JPU_PRODUCT_CODAJ12 12u

/* Keeps the device tree for the power controller's place; the unit itself
 * has no node in the tree the board boots with. */
void jpu_jh7110_install(const struct fdt *fdt);

/* Powers the unit, runs its clocks and lets go of its resets, once. KERR_OK,
 * or why not. It shares the video decoder's power domain. */
int jpu_jh7110_on(void);

uint32_t jpu_jh7110_read(uint32_t offset);
void jpu_jh7110_write(uint32_t offset, uint32_t value);

/* The product the unit says it is (12 for this one), and its revision; 0 while it is off. */
uint32_t jpu_jh7110_product(void);
uint32_t jpu_jh7110_revision(void);

#endif
