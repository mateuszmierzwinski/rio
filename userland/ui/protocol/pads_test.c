#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "pads.h"

static void test_a_report_read(void) {
    const uint8_t r[20] = {0x00, 0x14, 0x01, 0x90, 0x40, 0xff, 0x00, 0x80, 0xff, 0x7f, 0x34, 0x12, 0xfe, 0xff};
    struct pad_state s;
    assert(pads_xbox360_report(r, sizeof r, &s));
    assert(s.buttons == (PAD_UP | PAD_A | PAD_Y));
    assert(s.left_trigger == 0x40 && s.right_trigger == 0xff);
    assert(s.left_x == -32768 && s.left_y == 32767 && s.right_x == 0x1234 && s.right_y == -2);
}

static void test_other_packets_refused(void) {
    uint8_t r[20] = {0x01, 0x03, 0x0e}; /* its light's */
    struct pad_state s;
    assert(!pads_xbox360_report(r, sizeof r, &s));
    r[0] = 0x00, r[1] = 0x14;
    assert(!pads_xbox360_report(r, 19, &s)); /* cut short */
    assert(!pads_xbox360_report(NULL, 20, &s));
    r[2] = 0, r[3] = 0x08; /* the bit no button has */
    assert(pads_xbox360_report(r, sizeof r, &s) && s.buttons == 0);
}

static void test_which_device_is_a_pad(void) {
    /* The EasySMX X20's own configuration, as the board read it. */
    const uint8_t pad[] = {0x09, 0x02, 0x31, 0x00, 0x01, 0x01, 0x00, 0x80, 0x32, 0x09, 0x04, 0x00, 0x00, 0x02, 0xff, 0x5d,
                           0x01, 0x00, 0x11, 0x21, 0x00, 0x01, 0x01, 0x25, 0x81, 0x14, 0x00, 0x00, 0x00, 0x00, 0x13, 0x01,
                           0x08, 0x00, 0x00, 0x07, 0x05, 0x81, 0x03, 0x20, 0x00, 0x01, 0x07, 0x05, 0x01, 0x03, 0x20, 0x00,
                           0x08};
    uint8_t other[sizeof pad];
    memcpy(other, pad, sizeof pad);
    other[15] = 0xff; /* a maker's own interface that is no pad */
    assert(pads_is_xbox360(pad, sizeof pad));
    assert(!pads_is_xbox360(other, sizeof other));
    assert(!pads_is_xbox360(pad, 12)); /* cut before the interface is whole */
    assert(!pads_is_xbox360(NULL, 0));
}

static void test_the_area_written_and_read(void) {
    static struct pads_area a = {.magic = PADS_MAGIC};
    struct pad_state s = {.buttons = PAD_B, .left_trigger = 9, .left_x = -5, .right_y = 77};
    struct pad p;
    assert(pads_take(&a, 0, &p) && !p.present);
    pads_put(&a, 1, 0x045e, 0x028e, "a name far longer than a pad's name may be here");
    pads_move(&a, 1, &s);
    assert(pads_take(&a, 1, &p) && p.present && p.vendor == 0x045e && p.product == 0x028e);
    assert(strlen(p.name) == PAD_NAME_MAX - 1u && memcmp(&p.state, &s, sizeof s) == 0);
    assert(atomic_load(&a.changes) == 2u);
    pads_gone(&a, 1);
    assert(pads_take(&a, 1, &p) && !p.present && p.state.buttons == 0);
    assert(!pads_take(&a, PADS_MAX, &p));
    pads_move(&a, PADS_MAX, &s); /* no such place: nothing written */
    assert(atomic_load(&a.changes) == 3u);
}

static void test_a_writer_that_died_and_a_strange_area(void) {
    static struct pads_area a = {.magic = PADS_MAGIC}, strange;
    struct pad p;
    atomic_store(&a.pad[2].changes, 5u); /* odd for ever */
    assert(!pads_take(&a, 2, &p));
    assert(!pads_take(&strange, 0, &p));
    assert(!pads_take(NULL, 0, &p));
}

static void test_the_event_there_and_back(void) {
    struct pad p = {.present = true, .vendor = 0x045e, .product = 0x028e,
                    .state = {.buttons = PAD_Y | PAD_LEFT, .left_trigger = 200, .right_trigger = 3,
                              .left_x = -32768, .left_y = 32767, .right_x = -1, .right_y = 1}};
    struct pad back;
    struct window_event e = pads_event(7, 3, &p);
    assert(e.kind == EV_PAD && e.handle == 7);
    assert(pads_event_pad(&e, &back) == 3u);
    assert(back.present && back.vendor == p.vendor && back.product == p.product);
    assert(memcmp(&back.state, &p.state, sizeof p.state) == 0);
    p.present = false;
    e = pads_event(7, 0, &p);
    (void)pads_event_pad(&e, &back);
    assert(!back.present);
}

static void test_a_pad_as_keys(void) {
    struct pad p = {.present = true, .state = {.buttons = PAD_LEFT | PAD_A}};
    struct pads_keys keys = {0};
    struct pads_key_change change[PADS_KEYS];
    struct window_event e = pads_event(1, 0, &p);
    assert(pads_keys_changed(&keys, &e, change) == 2u);
    assert(change[0].keysym == 0xff51u && change[0].down && change[1].keysym == ' ' && change[1].down);
    assert(pads_keys_changed(&keys, &e, change) == 0u); /* held: nothing new */
    p.state = (struct pad_state){.left_x = 20000, .left_y = -20000, .buttons = PAD_A};
    e = pads_event(1, 0, &p);
    assert(pads_keys_changed(&keys, &e, change) == 3u); /* left let go; the stick is right and down */
    assert(change[0].keysym == 0xff51u && !change[0].down && change[1].keysym == 0xff53u && change[1].down);
    assert(change[2].keysym == 0xff54u && change[2].down);
    p.state = (struct pad_state){.left_x = 9000, .buttons = PAD_A}; /* a stick barely leaned is no key */
    e = pads_event(1, 0, &p);
    assert(pads_keys_changed(&keys, &e, change) == 2u && !change[0].down && !change[1].down);
    p.state = (struct pad_state){.buttons = PAD_A | PAD_B | PAD_START | PAD_BACK | PAD_X | PAD_UP};
    e = pads_event(1, 0, &p);
    assert(pads_keys_changed(&keys, &e, change) == 5u);
    assert(change[0].keysym == 0xff52u && change[1].keysym == 0xff1bu && change[2].keysym == 0xff0du);
    assert(change[3].keysym == 'p' && change[4].keysym == 'n');
    p.present = false; /* pulled out with buttons held: every key is let go */
    e = pads_event(1, 0, &p);
    assert(pads_keys_changed(&keys, &e, change) == 6u && !change[0].down && !change[5].down && keys.held == 0);
}

static void test_the_first_xbox_pad(void) {
    const uint8_t config[] = {9, 2, 32, 0, 1, 1, 0, 0x80, 50, 9, 4, 0, 0, 2, 0x58, 0x42, 0, 0,
                              7, 5, 0x81, 3, 32, 0, 4, 7, 5, 0x02, 3, 32, 0, 4};
    const uint8_t report[20] = {0x00, 0x14, 0x11, 0x00, 0xff, 0x10, 0x00, 0x80, 0x30, 0x00, 200, 7,
                                0x00, 0x80, 0xff, 0x7f, 0xff, 0xff, 0x01, 0x00};
    struct pad_state s;
    assert(pads_is_xbox_original(config, sizeof config) && !pads_is_xbox360(config, sizeof config));
    assert(!pads_is_xbox_original(config, 8) && !pads_is_xbox_original(NULL, 32));
    assert(pads_xbox_original_report(report, sizeof report, &s));
    assert(s.buttons == (PAD_UP | PAD_START | PAD_A | PAD_Y | PAD_RIGHT_BUMPER)); /* B is only touched: not held */
    assert(s.left_trigger == 200 && s.right_trigger == 7);
    assert(s.left_x == -32768 && s.left_y == 32767 && s.right_x == -1 && s.right_y == 1);
    assert(!pads_xbox_original_report(report, 19, &s) && !pads_xbox_original_report(NULL, 20, &s));
}

int main(void) {
    test_the_first_xbox_pad();
    test_a_pad_as_keys();
    test_a_report_read();
    test_other_packets_refused();
    test_which_device_is_a_pad();
    test_the_area_written_and_read();
    test_a_writer_that_died_and_a_strange_area();
    test_the_event_there_and_back();
    puts("pads: ok");
    return 0;
}
