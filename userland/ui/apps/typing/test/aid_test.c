/* aid: what is lit for a character and for a lesson's keys. */
#include "aid.h"

#include "check.h"

static void test_a_plain_key(void) {
    struct aid aid = aid_none();
    aid_add(&aid, 'j');
    CHECK(keyset_has(&aid.keys, 'j') && !aid.shift_left && !aid.shift_right);
    CHECK(aid_lights_finger(&aid, FINGER_RIGHT_INDEX) && !aid_lights_finger(&aid, FINGER_LEFT_LITTLE));
}

static void test_a_capital_lights_the_other_hand_too(void) {
    struct aid aid = aid_none();
    aid_add(&aid, 'J');
    CHECK(keyset_has(&aid.keys, 'j') && aid.shift_left && !aid.shift_right);
    CHECK(aid_lights_finger(&aid, FINGER_RIGHT_INDEX) && aid_lights_finger(&aid, FINGER_LEFT_LITTLE));
    aid = aid_for_text("A?");
    CHECK(aid.shift_left && aid.shift_right && keyset_has(&aid.keys, 'a') && keyset_has(&aid.keys, '/'));
}

static void test_nothing_to_light(void) {
    struct aid aid = aid_for_text(NULL);
    aid_add(&aid, '\n');
    aid_add(&aid, '\0');
    CHECK(aid.fingers == 0 && keyset_count(&aid.keys) == 0 && !aid_lights_finger(&aid, FINGERS));
}

int main(void) {
    RUN(test_a_plain_key);
    RUN(test_a_capital_lights_the_other_hand_too);
    RUN(test_nothing_to_light);
    return check_failures != 0;
}
