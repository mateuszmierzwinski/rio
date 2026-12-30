/* conf: the settings as text and back, and text nobody meant as settings. */
#include "conf.h"

#include <math.h>
#include <string.h>

#include "check.h"

static struct conf parsed(const char *text) {
    struct conf c;
    conf_parse(&c, text, text != NULL ? strlen(text) : 0);
    return c;
}

static bool is_default(const struct conf *c) {
    struct conf d;
    conf_default(&d);
    return c->volume == d.volume && c->eq.on && c->eq.preamp_db == 0.0f &&
           memcmp(c->eq.band_db, d.eq.band_db, sizeof d.eq.band_db) == 0;
}

static void test_there_and_back(void) {
    struct conf c, back;
    char text[CONF_TEXT];
    conf_default(&c);
    c.volume = 37, c.eq.on = false, c.eq.preamp_db = -4.5f;
    for (uint32_t b = 0; b < EQUALISER_BANDS; b++) {
        c.eq.band_db[b] = (float)b * 2.5f - 12.0f;
    }
    CHECK(conf_format(&c, text, sizeof text) < CONF_TEXT);
    conf_parse(&back, text, strlen(text));
    CHECK(back.volume == 37 && !back.eq.on && back.eq.preamp_db == -4.5f);
    CHECK(memcmp(back.eq.band_db, c.eq.band_db, sizeof c.eq.band_db) == 0);
    CHECK(conf_format(&c, text, 8) > 8 && strlen(text) == 7); /* too little room: cut, ended, and said */
}

static void test_nothing_is_the_default(void) {
    struct conf c = parsed(""), d = parsed(NULL), e = parsed("\n\n# only a comment\r\n");
    CHECK(is_default(&c) && is_default(&d) && is_default(&e));
    CHECK(c.volume == CONF_VOLUME_DEFAULT);
}

static void test_values_are_brought_into_range(void) {
    struct conf c = parsed("volume=900\npreamp=-99\nbands=40 -40 1e30 3\n");
    CHECK(c.volume == CONF_VOLUME_MAX && c.eq.preamp_db == -EQUALISER_DB_MAX);
    CHECK(c.eq.band_db[0] == EQUALISER_DB_MAX && c.eq.band_db[1] == -EQUALISER_DB_MAX && c.eq.band_db[2] == EQUALISER_DB_MAX);
    CHECK(c.eq.band_db[3] == 3.0f && c.eq.band_db[4] == 0.0f); /* the bands that are not there stay flat */
    c = parsed("volume=-5\n");
    CHECK(c.volume == 0);
    c = parsed("volume=49.6\r\nequaliser=off\r\n");
    CHECK(c.volume == 50 && !c.eq.on);
}

static void test_nonsense_changes_nothing(void) {
    static char big[1u << 20];
    struct conf c = parsed("volume=loud\nequaliser=maybe\npreamp=nan\nbands=inf x 3\nvolume\n=7\nnoise=1\nVOLUME=3\n volume=4\n");
    CHECK(is_default(&c));
    c = parsed("bands=1 2 three 4\n"); /* read as far as it is numbers */
    CHECK(c.eq.band_db[0] == 1.0f && c.eq.band_db[1] == 2.0f && c.eq.band_db[2] == 0.0f && c.eq.band_db[3] == 0.0f);
    memset(big, '9', sizeof big);
    memcpy(big, "volume=", 7);
    conf_parse(&c, big, sizeof big); /* a megabyte's line says nothing */
    CHECK(is_default(&c));
    memcpy(big + sizeof big - 11u, "\nvolume=12\n", 11);
    conf_parse(&c, big, sizeof big); /* and the line after it is read */
    CHECK(c.volume == 12);
}

static void test_a_nul_ends_its_line(void) {
    static const char text[] = "volume=3\0" "9\nequaliser=off\n";
    struct conf c;
    conf_parse(&c, text, sizeof text - 1u);
    CHECK(c.volume == 3 && !c.eq.on);
}

static void test_format_never_writes_nonsense(void) {
    struct conf c, back;
    char text[CONF_TEXT];
    conf_default(&c);
    c.volume = 4000000000u, c.eq.preamp_db = NAN, c.eq.band_db[9] = 1e30f;
    CHECK(conf_format(&c, text, sizeof text) < CONF_TEXT);
    conf_parse(&back, text, strlen(text));
    CHECK(back.volume == CONF_VOLUME_MAX && back.eq.preamp_db == 0.0f && back.eq.band_db[9] == EQUALISER_DB_MAX);
}

int main(void) {
    test_there_and_back();
    test_nothing_is_the_default();
    test_values_are_brought_into_range();
    test_nonsense_changes_nothing();
    test_a_nul_ends_its_line();
    test_format_never_writes_nonsense();
    return failures != 0;
}
