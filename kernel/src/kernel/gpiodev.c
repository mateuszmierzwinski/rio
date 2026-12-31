#include "kernel/gpiodev.h"

#include <stddef.h>

#include "core/errno.h"
#include "core/vf2_header.h"
#include "kernel/chardev.h"
#include "kernel/file.h"
#include "kernel/uspace.h"

#define PADS 64u

static struct {
    struct gpio_port port;
    const struct file *held[PADS]; /* whose output each pad is */
    uint8_t state[PADS];           /* GPIO_STATE_* */
    bool up;
} gpio;

/* The request's pad when it is one a program may take. */
static int32_t take_pin(virt_t arg, struct gpio_pin *p) {
    if (uspace_copy_in(p, arg, sizeof *p) != KERR_OK) {
        return KERR_FAULT;
    }
    return p->pad < PADS && vf2_header_position_of(p->pad) != 0 ? KERR_OK : KERR_PERM;
}

static bool is_anothers(const struct file *f, uint32_t pad) {
    return gpio.held[pad] != NULL && gpio.held[pad] != f;
}

static int32_t make_input(uint32_t pad) {
    int rc = gpio.port.set_input(gpio.port.self, pad);
    if (rc == KERR_OK) {
        gpio.held[pad] = NULL;
        gpio.state[pad] = GPIO_STATE_INPUT;
    }
    return rc;
}

static int32_t set_mode(const struct file *f, const struct gpio_pin *p) {
    int rc;
    if (p->value > GPIO_OUTPUT_HIGH) {
        return KERR_INVAL;
    }
    if (is_anothers(f, p->pad)) {
        return KERR_BUSY;
    }
    if (p->value == GPIO_INPUT) {
        return make_input(p->pad);
    }
    rc = gpio.port.set_output(gpio.port.self, p->pad, p->value == GPIO_OUTPUT_HIGH);
    if (rc == KERR_OK) {
        gpio.held[p->pad] = f;
        gpio.state[p->pad] = GPIO_STATE_OUTPUT;
    }
    return rc;
}

static int32_t write_level(const struct file *f, const struct gpio_pin *p) {
    if (gpio.held[p->pad] != f || gpio.state[p->pad] != GPIO_STATE_OUTPUT) {
        return KERR_BUSY; /* not this descriptor's output */
    }
    return gpio.port.set_output(gpio.port.self, p->pad, p->value != 0);
}

static int32_t read_level(virt_t arg, struct gpio_pin *p) {
    bool high = false;
    int rc = gpio.port.read(gpio.port.self, p->pad, &high);
    if (rc != KERR_OK) {
        return rc;
    }
    p->value = high ? 1u : 0u;
    return uspace_copy_out(arg, p, sizeof *p) == KERR_OK ? 0 : KERR_FAULT;
}

static void describe(uint32_t position, struct gpio_position *out) {
    const struct vf2_position *at = vf2_header_position(position);
    bool high = false;
    *out = (struct gpio_position){.kind = at->kind, .pad = at->pad};
    for (uint32_t i = 0; i + 1u < GPIO_ROLE_LEN && at->role[i] != '\0'; i++) {
        out->role[i] = at->role[i];
    }
    if (at->pad == VF2_NO_PAD) {
        return;
    }
    out->state = gpio.state[at->pad];
    out->level = gpio.port.read(gpio.port.self, at->pad, &high) == KERR_OK && high ? 1u : 0u;
}

static int32_t answer_header(virt_t arg) {
    static struct gpio_header h; /* under the kernel lock, as every ioctl is */
    for (uint32_t p = 1; p <= VF2_HEADER_POSITIONS; p++) {
        describe(p, &h.position[p - 1u]);
    }
    return uspace_copy_out(arg, &h, sizeof h) == KERR_OK ? 0 : KERR_FAULT;
}

static int32_t answer_levels(virt_t arg) {
    uint64_t all = 0;
    int rc = gpio.port.levels(gpio.port.self, &all);
    if (rc != KERR_OK) {
        return rc;
    }
    all &= vf2_header_mask(); /* only the header's pads are a program's to know */
    return uspace_copy_out(arg, &all, sizeof all) == KERR_OK ? 0 : KERR_FAULT;
}

/* The four pads become the SPI controller's: nobody's output, and said
 * untouched, which is what "as the board's tree has them" reads as. */
static int32_t give_spi0_its_pads(void) {
    static const uint8_t pads[] = {48, 49, 52, 53};
    int rc;
    for (uint32_t i = 0; i < sizeof pads; i++) {
        if (gpio.held[pads[i]] != NULL) {
            return KERR_BUSY;
        }
    }
    rc = gpio.port.route_spi0(gpio.port.self);
    for (uint32_t i = 0; rc == KERR_OK && i < sizeof pads; i++) {
        gpio.state[pads[i]] = GPIO_STATE_UNTOUCHED;
    }
    return rc;
}

static int32_t pin_request(struct file *f, uint32_t request, virt_t arg) {
    struct gpio_pin p;
    int32_t rc = take_pin(arg, &p);
    if (rc != KERR_OK) {
        return rc;
    }
    switch (request) {
    case GPIO_IOC_MODE:
        return set_mode(f, &p);
    case GPIO_IOC_WRITE:
        return write_level(f, &p);
    case GPIO_IOC_READ:
        return read_level(arg, &p);
    default: /* GPIO_IOC_RELEASE */
        return is_anothers(f, p.pad) ? KERR_BUSY : make_input(p.pad);
    }
}

static int32_t gpio_ioctl(struct file *f, uint32_t request, virt_t arg) {
    switch (request) {
    case GPIO_IOC_MODE:
    case GPIO_IOC_WRITE:
    case GPIO_IOC_READ:
    case GPIO_IOC_RELEASE:
        return pin_request(f, request, arg);
    case GPIO_IOC_HEADER:
        return answer_header(arg);
    case GPIO_IOC_LEVELS:
        return answer_levels(arg);
    case GPIO_IOC_SPI0:
        return give_spi0_its_pads();
    default:
        return KERR_NOTTY;
    }
}

/* A descriptor that goes leaves nothing driven. */
static void gpio_release(struct file *f) {
    for (uint32_t pad = 0; pad < PADS; pad++) {
        if (gpio.held[pad] == f) {
            (void)make_input(pad);
        }
    }
}

static const struct file_ops gpio_ops = {
    .ioctl = gpio_ioctl,
    .release = gpio_release,
};

int gpiodev_install(const struct gpio_port *port) {
    int rc;
    if (gpio.up) {
        return KERR_EXIST;
    }
    gpio.port = *port;
    rc = chardev_register(&(struct chardev){.path = "/dev/gpio", .ops = &gpio_ops, .owner = {.mode = 0600u},
                                            .major = 254, .minor = 0});
    gpio.up = rc == KERR_OK;
    return rc;
}
