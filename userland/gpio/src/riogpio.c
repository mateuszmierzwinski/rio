#include "riogpio.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* The kernel's requests (kernel/src/kernel/gpiodev.h). */
#define IOC_MODE 0x40084701u
#define IOC_WRITE 0x40084702u
#define IOC_READ 0xc0084703u
#define IOC_RELEASE 0x40084704u
#define IOC_HEADER 0x80004705u
#define IOC_LEVELS 0x80084706u
#define IOC_SPI0 0x00004707u
#define MODE_INPUT 0u
#define MODE_OUTPUT_LOW 1u
#define MODE_OUTPUT_HIGH 2u

struct pin_request {
    uint32_t pad;
    uint32_t value;
};

int gpio_open(void) {
    int g = open(GPIO_DEVICE, O_RDWR | O_CLOEXEC);
    return g >= 0 ? g : -errno;
}

void gpio_close(int g) {
    if (g >= 0) {
        (void)close(g);
    }
}

/* One request about one pad: 0, or a negative errno. */
static int ask(int g, unsigned long request, struct pin_request *r) {
    return ioctl(g, request, r) == 0 ? 0 : -errno;
}

int gpio_output(int g, uint32_t pad, bool high) {
    struct pin_request r = {pad, high ? MODE_OUTPUT_HIGH : MODE_OUTPUT_LOW};
    return ask(g, IOC_MODE, &r);
}

int gpio_input(int g, uint32_t pad) {
    struct pin_request r = {pad, MODE_INPUT};
    return ask(g, IOC_MODE, &r);
}

int gpio_write(int g, uint32_t pad, bool high) {
    struct pin_request r = {pad, high ? 1u : 0u};
    return ask(g, IOC_WRITE, &r);
}

int gpio_read(int g, uint32_t pad) {
    struct pin_request r = {pad, 0};
    int rc = ask(g, IOC_READ, &r);
    return rc != 0 ? rc : (int)(r.value != 0);
}

int gpio_release(int g, uint32_t pad) {
    struct pin_request r = {pad, 0};
    return ask(g, IOC_RELEASE, &r);
}

int gpio_read_header(int g, struct gpio_header *out) {
    return ioctl(g, IOC_HEADER, out) == 0 ? 0 : -errno;
}

int gpio_levels(int g, uint64_t *all) {
    return ioctl(g, IOC_LEVELS, all) == 0 ? 0 : -errno;
}

int gpio_give_spi0(int g) {
    return ioctl(g, IOC_SPI0, 0) == 0 ? 0 : -errno;
}

uint32_t gpio_position_of(const struct gpio_header *h, uint32_t pad) {
    for (uint32_t i = 0; i < GPIO_POSITIONS; i++) {
        if (h->position[i].pad == pad && pad != GPIO_NO_PAD) {
            return i + 1u;
        }
    }
    return 0;
}

void gpio_position_name(const struct gpio_position *p, char *out, uint32_t room) {
    static const char *const fixed[] = {"3V3", "5V", "GND"};
    if (p->kind <= GPIO_KIND_GROUND) {
        snprintf(out, room, "%s", fixed[p->kind]);
    } else {
        snprintf(out, room, "GPIO%u", p->pad);
    }
}
