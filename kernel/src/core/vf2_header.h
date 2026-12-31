/* vf2_header — the VisionFive 2's 40-pin header: which JH7110 pad each
 * position is, and what the board's own device tree uses it for.
 *
 * **These are the only pads a program may drive.** The pads the board
 * itself lives on are not on the header and so are not in this table: the
 * power chip's bus (19, 20), the SD card and eMMC, PCIe's resets, the
 * monitor's hot-plug line, the sound output. The table was checked against
 * the v1.3b device tree's pin groups: none of them names a pad listed here
 * except the header's own functions (i2c0, spi0, pwm0, pwm1, uart0).
 * Positions 8 and 10 are the serial console and are listed as such: they
 * are shown, not given.
 *
 * Pure: host-tested. */
#ifndef MINIKERN_CORE_VF2_HEADER_H
#define MINIKERN_CORE_VF2_HEADER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VF2_HEADER_POSITIONS 40u
#define VF2_NO_PAD 0xffu

enum vf2_position_kind {
    VF2_POWER_3V3,
    VF2_POWER_5V,
    VF2_GROUND,
    VF2_PAD,     /* a pad a program may take */
    VF2_CONSOLE, /* a pad the serial console is on: never given */
};

struct vf2_position {
    uint8_t kind;
    uint8_t pad;      /* the JH7110 sys pad, VF2_NO_PAD for power and ground */
    const char *role; /* what the board's tree makes of it when nobody took it: "I2C0 SDA", "" for none */
};

/* Position 1..40; NULL outside. */
static inline const struct vf2_position *vf2_header_position(uint32_t position) {
    static const struct vf2_position table[VF2_HEADER_POSITIONS] = {
        {VF2_POWER_3V3, VF2_NO_PAD, ""}, {VF2_POWER_5V, VF2_NO_PAD, ""},
        {VF2_PAD, 58, "I2C0 SDA"},       {VF2_POWER_5V, VF2_NO_PAD, ""},
        {VF2_PAD, 57, "I2C0 SCL"},       {VF2_GROUND, VF2_NO_PAD, ""},
        {VF2_PAD, 55, ""},               {VF2_CONSOLE, 5, "UART0 TX"},
        {VF2_GROUND, VF2_NO_PAD, ""},    {VF2_CONSOLE, 6, "UART0 RX"},
        {VF2_PAD, 42, ""},               {VF2_PAD, 38, ""},
        {VF2_PAD, 43, ""},               {VF2_GROUND, VF2_NO_PAD, ""},
        {VF2_PAD, 47, ""},               {VF2_PAD, 54, ""},
        {VF2_POWER_3V3, VF2_NO_PAD, ""}, {VF2_PAD, 51, ""},
        {VF2_PAD, 52, "SPI0 MOSI"},      {VF2_GROUND, VF2_NO_PAD, ""},
        {VF2_PAD, 53, "SPI0 MISO"},      {VF2_PAD, 50, ""},
        {VF2_PAD, 48, "SPI0 SCLK"},      {VF2_PAD, 49, "SPI0 CS"},
        {VF2_GROUND, VF2_NO_PAD, ""},    {VF2_PAD, 56, ""},
        {VF2_PAD, 45, ""},               {VF2_PAD, 40, ""},
        {VF2_PAD, 37, ""},               {VF2_GROUND, VF2_NO_PAD, ""},
        {VF2_PAD, 39, ""},               {VF2_PAD, 46, "PWM0"},
        {VF2_PAD, 59, "PWM1"},           {VF2_GROUND, VF2_NO_PAD, ""},
        {VF2_PAD, 63, ""},               {VF2_PAD, 36, ""},
        {VF2_PAD, 60, ""},               {VF2_PAD, 61, ""},
        {VF2_GROUND, VF2_NO_PAD, ""},    {VF2_PAD, 44, ""},
    };
    return position >= 1u && position <= VF2_HEADER_POSITIONS ? &table[position - 1u] : NULL;
}

/* The header position of a pad a program may take, 0 when it is not one
 * (not on the header, or the console's). */
static inline uint32_t vf2_header_position_of(uint32_t pad) {
    for (uint32_t p = 1; p <= VF2_HEADER_POSITIONS; p++) {
        const struct vf2_position *at = vf2_header_position(p);
        if (at->kind == VF2_PAD && at->pad == pad) {
            return p;
        }
    }
    return 0;
}

/* The pads a program may take, as bits: bit n for pad n. */
static inline uint64_t vf2_header_mask(void) {
    uint64_t mask = 0;
    for (uint32_t p = 1; p <= VF2_HEADER_POSITIONS; p++) {
        const struct vf2_position *at = vf2_header_position(p);
        mask |= at->kind == VF2_PAD ? 1ull << at->pad : 0;
    }
    return mask;
}

#endif
