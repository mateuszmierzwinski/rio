/* riogpio — RIO's GPIO library (plan K11.7): the 40-pin header's pads for
 * programs. A pad is named by its JH7110 number, the one printed in the
 * board's pinout ("GPIO44" is 44, at header position 40).
 *
 *   int g = gpio_open();
 *   gpio_output(g, 44, true);      the pad driven high
 *   gpio_write(g, 44, false);      and low
 *   gpio_input(g, 60);
 *   int level = gpio_read(g, 60);  0 or 1
 *   gpio_close(g);                 every pad this program drove is an input again
 *
 * Every call answers 0 (gpio_read: the level) or a negative errno:
 * -EPERM for a pad that is not on the header or is the console's, -EBUSY
 * for a pad another program drives or one written without being made an
 * output first. Only the header's pads can be taken: the pads the board
 * itself needs are not reachable through this library at all. */
#ifndef RIO_GPIO_H
#define RIO_GPIO_H

#include <stdbool.h>
#include <stdint.h>

#define GPIO_DEVICE "/dev/gpio"
#define GPIO_POSITIONS 40u
#define GPIO_NO_PAD 0xffu
#define GPIO_ROLE_LEN 12u

/* What a header position is. */
enum gpio_kind { GPIO_KIND_3V3, GPIO_KIND_5V, GPIO_KIND_GROUND, GPIO_KIND_PAD, GPIO_KIND_CONSOLE };

/* How a pad stands. */
enum gpio_state { GPIO_UNTOUCHED, GPIO_IS_INPUT, GPIO_IS_OUTPUT };

/* One position of the header, as the kernel reports it (its layout is the
 * kernel's `struct gpio_position`; test/abi_test.c holds the two together). */
struct gpio_position {
    uint8_t kind;  /* enum gpio_kind */
    uint8_t pad;   /* GPIO_NO_PAD for power and ground */
    uint8_t state; /* enum gpio_state */
    uint8_t level; /* 0 or 1, as read now */
    char role[GPIO_ROLE_LEN]; /* what the board makes of it when nobody took it: "I2C0 SDA", "" */
};

struct gpio_header {
    struct gpio_position position[GPIO_POSITIONS]; /* [0] is position 1 */
};

/* The descriptor to pass to the rest, or a negative errno. */
int gpio_open(void);
void gpio_close(int g);

int gpio_output(int g, uint32_t pad, bool high);
int gpio_input(int g, uint32_t pad);
int gpio_write(int g, uint32_t pad, bool high);
int gpio_read(int g, uint32_t pad);
/* The pad an input again and anybody's. */
int gpio_release(int g, uint32_t pad);
/* Every position of the header and how each pad stands now. */
int gpio_read_header(int g, struct gpio_header *out);

/* Every header pad's level at one moment, bit n of *all for pad n: what a
 * listener reads again and again (one request, whatever the pads). */
int gpio_levels(int g, uint64_t *all);

/* The header's SPI positions (19 MOSI, 21 MISO, 23 clock, 24 select) given
 * to the SPI controller, for /dev/spidev0.0. -EBUSY while a program drives
 * one of them. They stay the controller's until a program takes one again. */
int gpio_give_spi0(int g);

/* The header position (1..40) of a pad in `h`, 0 when it is not there. */
uint32_t gpio_position_of(const struct gpio_header *h, uint32_t pad);
/* A position said in a few words: "GPIO44", "GND", "3V3", "5V". */
void gpio_position_name(const struct gpio_position *p, char *out, uint32_t room);

#endif
