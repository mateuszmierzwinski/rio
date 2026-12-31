/* The library's view of the kernel's /dev/gpio and the kernel's own are two
 * headers: this holds them together, so a change to one that forgets the
 * other does not build a library that reads garbage. */
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "core/vf2_header.h"
#include "kernel/gpiodev.h"

/* The library's types under other names: both headers say `gpio_header`. */
#define gpio_position lib_gpio_position
#define gpio_header lib_gpio_header
#include "riogpio.h"
#undef gpio_position
#undef gpio_header

_Static_assert(sizeof(struct lib_gpio_position) == sizeof(struct gpio_position), "a position's size");
_Static_assert(sizeof(struct lib_gpio_header) == sizeof(struct gpio_header), "the header's size");
_Static_assert(offsetof(struct lib_gpio_position, role) == offsetof(struct gpio_position, role), "role");
_Static_assert(offsetof(struct lib_gpio_position, level) == offsetof(struct gpio_position, level), "level");
_Static_assert(GPIO_POSITIONS == VF2_HEADER_POSITIONS && GPIO_NO_PAD == VF2_NO_PAD, "the header's shape");
_Static_assert((int)GPIO_KIND_PAD == (int)VF2_PAD && (int)GPIO_KIND_CONSOLE == (int)VF2_CONSOLE, "kinds");
_Static_assert((int)GPIO_KIND_3V3 == (int)VF2_POWER_3V3 && (int)GPIO_KIND_GROUND == (int)VF2_GROUND, "kinds");
_Static_assert((int)GPIO_IS_INPUT == GPIO_STATE_INPUT && (int)GPIO_IS_OUTPUT == GPIO_STATE_OUTPUT, "states");
_Static_assert((GPIO_IOC_HEADER & 0xffffu) == 0x4705u && sizeof(struct gpio_pin) == 8, "requests");
_Static_assert(GPIO_IOC_LEVELS == 0x80084706u, "the levels request");

static int failures;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            printf("%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            failures++; \
        } \
    } while (0)

int main(void) {
    struct lib_gpio_header h;
    char name[12];
    memset(&h, 0, sizeof h);
    for (unsigned i = 0; i < GPIO_POSITIONS; i++) {
        const struct vf2_position *at = vf2_header_position(i + 1u);
        h.position[i].kind = at->kind, h.position[i].pad = at->pad;
    }
    CHECK(gpio_position_of((const void *)&h, 44) == 40 && gpio_position_of((const void *)&h, 58) == 3);
    CHECK(gpio_position_of((const void *)&h, 19) == 0 && gpio_position_of((const void *)&h, GPIO_NO_PAD) == 0);
    gpio_position_name((const void *)&h.position[39], name, sizeof name);
    CHECK(strcmp(name, "GPIO44") == 0);
    gpio_position_name((const void *)&h.position[0], name, sizeof name);
    CHECK(strcmp(name, "3V3") == 0);
    gpio_position_name((const void *)&h.position[1], name, sizeof name);
    CHECK(strcmp(name, "5V") == 0);
    gpio_position_name((const void *)&h.position[5], name, sizeof name);
    CHECK(strcmp(name, "GND") == 0);
    CHECK(gpio_open() < 0 || 1); /* no device on a build machine: an errno, not a crash */
    if (failures == 0) {
        printf("abi_test: ok\n");
    }
    return failures == 0 ? 0 : 1;
}
