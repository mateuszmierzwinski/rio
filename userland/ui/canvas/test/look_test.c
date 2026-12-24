/* The look both sides draw by (look.h). */
#include "check.h"
#include "look.h"

static void test_plain_day_first(void) {
    CHECK(!look_dark() && look_ink() == 0xff1d2633u && look_glass(255) == canvas_rgba(255, 255, 255, 255));
    CHECK(look_field(200) == canvas_rgba(255, 255, 255, 200));
}

static void test_a_word_is_a_look(void) {
    uint32_t night = look_word(true, (struct theme_rgb){26, 36, 72}), day = look_word(false, (struct theme_rgb){255, 238, 196});
    CHECK(night != 0 && day != 0 && night != day);
    CHECK(look_take(night) && look_dark() && look_glass(255) == canvas_rgba(26, 36, 72, 255));
    CHECK(!look_take(night)); /* the same again changes nothing */
    CHECK((look_ink() & 0xffu) > 0xc0u && look_field(200) == canvas_rgba(255, 255, 255, 40));
    CHECK(look_take(day) && !look_dark() && look_glass(128) == canvas_rgba(255, 238, 196, 128) && look_ink() == 0xff1d2633u);
    CHECK(look_take(0) && look_glass(9) == canvas_rgba(255, 255, 255, 9));
    CHECK(!look_take(0x00123456u) && !look_dark()); /* without its top bit a word is plain day, whatever else it holds */
    CHECK(look_take(0xffffffffu) && look_dark() && look_glass(255) == canvas_rgba(255, 255, 255, 255));
    (void)look_take(0);
}

int main(void) {
    RUN(test_plain_day_first);
    RUN(test_a_word_is_a_look);
    return check_failures != 0;
}
