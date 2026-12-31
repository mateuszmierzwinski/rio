/* gpiodev — the 40-pin header's pads as `/dev/gpio` (plan K11.7): a program
 * makes a pad an output at a level or an input, sets it, reads it, and gets
 * the whole header's map and state in one call. RIO's own interface (the
 * system's GPIO library, userland/gpio, is what programs use).
 *
 * Only the header's pads (core/vf2_header.h) are given; any other number is
 * KERR_PERM, whoever asks. A pad a program made an output is that
 * descriptor's until it is released or the descriptor goes, and it is made
 * an input again then: nothing is left driven by a program that ended.
 * Root only, 0600.
 *
 *   GPIO_IOC_MODE     struct gpio_pin  value: GPIO_INPUT, GPIO_OUTPUT_LOW, GPIO_OUTPUT_HIGH
 *   GPIO_IOC_WRITE    struct gpio_pin  value: 0 or 1; the pad must be this descriptor's output
 *   GPIO_IOC_READ     struct gpio_pin  value out: the level at the pad
 *   GPIO_IOC_RELEASE  struct gpio_pin  the pad an input again, anybody's
 *   GPIO_IOC_HEADER   struct gpio_header out: every position of the header
 *   GPIO_IOC_LEVELS   uint64_t out: every header pad's level at one moment, bit n for pad n
 *                     (what a listener reads again and again; other bits are 0)
 *   GPIO_IOC_SPI0     no argument: the header's four SPI0 positions (19, 21, 23, 24) given to the
 *                     SPI controller, as the board's device tree has them, for /dev/spidev0.0;
 *                     KERR_BUSY while a program drives one of them
 */
#ifndef MINIKERN_KERNEL_GPIODEV_H
#define MINIKERN_KERNEL_GPIODEV_H

#include <stdbool.h>
#include <stdint.h>

#define GPIO_IOC_MODE    0x40084701u
#define GPIO_IOC_WRITE   0x40084702u
#define GPIO_IOC_READ    0xc0084703u
#define GPIO_IOC_RELEASE 0x40084704u
#define GPIO_IOC_HEADER  0x80004705u
#define GPIO_IOC_LEVELS  0x80084706u
#define GPIO_IOC_SPI0    0x00004707u

#define GPIO_INPUT       0u
#define GPIO_OUTPUT_LOW  1u
#define GPIO_OUTPUT_HIGH 2u

#define GPIO_ROLE_LEN 12u

struct gpio_pin {
    uint32_t pad; /* the JH7110 pad's number, as printed beside the header ("GPIO44") */
    uint32_t value;
};

/* One header position. `state`: GPIO_STATE_*. */
#define GPIO_STATE_UNTOUCHED 0u /* as the board's start left it (its `role`, or nothing) */
#define GPIO_STATE_INPUT     1u
#define GPIO_STATE_OUTPUT    2u

struct gpio_position {
    uint8_t kind;  /* enum vf2_position_kind */
    uint8_t pad;   /* 0xff: power or ground */
    uint8_t state;
    uint8_t level; /* what the pad reads now: 0 or 1 */
    char role[GPIO_ROLE_LEN];
};

struct gpio_header {
    struct gpio_position position[40]; /* [0] is position 1 */
};

/* The pads, through the composition root. */
struct gpio_port {
    int (*set_output)(void *self, uint32_t pad, bool high);
    int (*set_input)(void *self, uint32_t pad);
    int (*read)(void *self, uint32_t pad, bool *high);
    int (*levels)(void *self, uint64_t *all); /* every pad's input level, bit n for pad n */
    int (*route_spi0)(void *self);            /* pads 48, 49, 52, 53 to the SPI controller */
    void *self;
};

int gpiodev_install(const struct gpio_port *port);

#endif
