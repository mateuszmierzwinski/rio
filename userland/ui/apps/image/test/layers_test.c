/* layers: one pixel put on another against values worked out by hand (wholly
 * opaque, wholly see-through, half and half, each blend mode, the rounding
 * of premultiplied pixels made straight), then the document's own changes
 * and what is seen of it. */
#include "layers.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"

#define RED 0xffff0000u
#define BLUE 0xff0000ffu

static void test_alpha_at_an_opacity(void) {
    CHECK(layer_alpha_at(255, 100) == 255u);
    CHECK(layer_alpha_at(255, 50) == 128u); /* 127.5 rounds up */
    CHECK(layer_alpha_at(255, 0) == 0u);
    CHECK(layer_alpha_at(128, 50) == 64u);
    CHECK(layer_alpha_at(1, 50) == 1u); /* 0.5 rounds up */
    CHECK(layer_alpha_at(1, 49) == 0u);
}

static void test_opaque_and_see_through(void) {
    CHECK(layer_mix(BLUE, RED, 255, BLEND_NORMAL) == RED);          /* opaque over opaque: the upper one */
    CHECK(layer_mix(BLUE, RED, 0, BLEND_NORMAL) == BLUE);           /* nothing over something: the lower one, exactly */
    CHECK(layer_mix(0x80123456u, RED, 0, BLEND_NORMAL) == 0x80123456u);
    CHECK(layer_mix(0, 0xff123456u, 0, BLEND_NORMAL) == 0u);         /* nothing over nothing */
    CHECK(layer_mix(0, 0xff123456u, 128, BLEND_NORMAL) == 0x80123456u); /* over nothing: its own colour, its alpha */
    CHECK(layer_mix(0x00ffffffu, 0xff123456u, 255, BLEND_NORMAL) == 0xff123456u); /* a hidden colour does not show */
    CHECK(layer_mix(BLUE, RED, 999, BLEND_NORMAL) == RED);           /* an alpha past 255 is 255 */
}

static void test_half_and_half(void) {
    /* 128/255 of red over opaque blue: red 128.5 -> 128, blue 127.5 -> 127, alpha 128 + 127 = 255. */
    CHECK(layer_mix(BLUE, RED, 128, BLEND_NORMAL) == 0xff80007fu);
    /* 128/255 of black over half-seen white: alpha 128 + 128 x 127 / 255 = 192; white 127 x 128 x 255 / (192 x 255) = 84.67 -> 85. */
    CHECK(layer_mix(0x80ffffffu, 0xff000000u, 128, BLEND_NORMAL) == 0xc0555555u);
}

static void test_blend_modes(void) {
    CHECK(layer_mix(0xff808080u, 0xff808080u, 255, BLEND_MULTIPLY) == 0xff404040u); /* 128 x 128 / 255 = 64.25 */
    CHECK(layer_mix(0xff808080u, 0xff808080u, 255, BLEND_SCREEN) == 0xffc0c0c0u);   /* 128 + 128 - 64 */
    CHECK(layer_mix(0xff336699u, 0xffffffffu, 255, BLEND_MULTIPLY) == 0xff336699u); /* by white: unchanged */
    CHECK(layer_mix(0xff336699u, 0xff000000u, 255, BLEND_MULTIPLY) == 0xff000000u);
    CHECK(layer_mix(0xff336699u, 0xff000000u, 255, BLEND_SCREEN) == 0xff336699u);   /* with black: unchanged */
    CHECK(layer_mix(0xff336699u, 0xffffffffu, 255, BLEND_SCREEN) == 0xffffffffu);
    CHECK(layer_mix(0, 0xff808080u, 255, BLEND_MULTIPLY) == 0xff808080u);           /* nothing under it to blend with */
    CHECK(layer_mix(0xff808080u, 0xff808080u, 255, 99) == 0xff808080u);             /* an unknown mode is Normal */
    CHECK(strcmp(layer_blend_name(BLEND_SCREEN), "Screen") == 0 && layer_blend_name(BLENDS)[0] == '\0');
}

static void test_premultiplied_made_straight(void) {
    static const uint8_t alphas[] = {1, 2, 127, 128, 254, 255};
    CHECK(layer_straight(0xff123456u) == 0xff123456u);
    CHECK(layer_straight(0) == 0u && layer_straight(0x00ffffffu) == 0u);
    CHECK(layer_straight(0x80808080u) == 0x80ffffffu); /* 128 of 128 is all of it */
    CHECK(layer_straight(0x80404040u) == 0x80808080u); /* 64 x 255 / 128 = 127.5 -> 128 */
    CHECK(layer_straight(0x10ffffffu) == 0x10ffffffu); /* more colour than alpha allows: kept at 255 */
    for (size_t i = 0; i < sizeof alphas; i++) { /* the ends of the range come back exactly at any alpha */
        CHECK(layer_straight(canvas_rgba(255, 0, 255, alphas[i])) == ((uint32_t)alphas[i] << 24 | 0xff00ffu));
    }
    for (uint32_t c = 0; c < 256u; c++) { /* at full alpha nothing is rounded */
        CHECK(layer_straight(canvas_rgba((uint8_t)c, (uint8_t)(255u - c), 7, 255)) == (0xff000007u | c << 16 | (255u - c) << 8));
    }
}

static void test_the_limits(void) {
    struct document d;
    CHECK(doc_size_allowed(4096, 4096, 1) && doc_size_allowed(4096, 4096, 4) && doc_size_allowed(DOC_SIDE_MAX, 2048, 1));
    CHECK(!doc_size_allowed(4096, 4096, 5));              /* more than 64 megapixels in all */
    CHECK(!doc_size_allowed(DOC_SIDE_MAX, DOC_SIDE_MAX, 1)); /* more than 16 megapixels a layer */
    CHECK(!doc_size_allowed(DOC_SIDE_MAX + 1, 1, 1) && !doc_size_allowed(1, DOC_SIDE_MAX + 1, 1));
    CHECK(!doc_size_allowed(0, 10, 1) && !doc_size_allowed(10, 0, 1) && !doc_size_allowed(-1, -1, 1));
    CHECK(!doc_size_allowed(INT32_MAX, INT32_MAX, 1) && !doc_size_allowed(1, 1, DOC_LAYERS_MAX + 1u));
    CHECK(!doc_begin(&d, 0, 5) && d.width == 0 && d.count == 0);
    CHECK(doc_begin(&d, 1, 1));
    for (uint32_t i = 0; i < DOC_LAYERS_MAX; i++) {
        CHECK(doc_add(&d, "L"));
    }
    CHECK(!doc_add(&d, "one too many") && d.count == DOC_LAYERS_MAX && !doc_duplicate(&d));
    CHECK(!doc_insert(&d, 0, "x", NULL));
    doc_end(&d);
    CHECK(d.count == 0 && d.width == 0);
}

static void test_layers_come_and_go(void) {
    struct document d;
    CHECK(doc_begin(&d, 4, 3) && !doc_duplicate(&d) && !doc_merge_down(&d) && !doc_lower(&d) && !doc_flatten(&d));
    CHECK(doc_add(&d, "A") && d.count == 1 && d.active == 0 && d.layer[0].px[11] == 0 && d.layer[0].opacity == LAYER_OPAQUE);
    CHECK(d.layer[0].visible && d.layer[0].blend == BLEND_NORMAL && strcmp(d.layer[0].name, "A") == 0);
    CHECK(!doc_delete(&d)); /* the last layer stays */
    d.layer[0].px[5] = RED;
    CHECK(doc_add(&d, "B") && d.count == 2 && d.active == 1);
    d.layer[1].px[5] = BLUE, d.layer[1].opacity = 40, d.layer[1].blend = BLEND_SCREEN, d.layer[1].visible = false;
    CHECK(doc_duplicate(&d) && d.count == 3 && d.active == 2 && strcmp(d.layer[2].name, "B copy") == 0);
    CHECK(d.layer[2].px != d.layer[1].px && d.layer[2].px[5] == BLUE && d.layer[2].opacity == 40);
    CHECK(d.layer[2].blend == BLEND_SCREEN && !d.layer[2].visible);
    CHECK(!doc_raise(&d) && doc_lower(&d) && d.active == 1 && strcmp(d.layer[1].name, "B copy") == 0);
    CHECK(doc_lower(&d) && d.active == 0 && !doc_lower(&d) && strcmp(d.layer[1].name, "A") == 0);
    CHECK(doc_raise(&d) && d.active == 1 && strcmp(d.layer[0].name, "A") == 0);
    CHECK(doc_delete(&d) && d.count == 2 && d.active == 0 && strcmp(d.layer[1].name, "B") == 0);
    CHECK(!doc_insert(&d, 3, "past the top", NULL) && d.count == 2);
    CHECK(doc_insert(&d, 0, "under", NULL) && d.count == 3 && d.active == 0 && strcmp(d.layer[1].name, "A") == 0);
    doc_end(&d);
}

static void test_a_long_name_is_cut(void) {
    struct document d;
    CHECK(doc_begin(&d, 1, 1) && doc_add(&d, "a name that is a good deal longer than a layer's name may be"));
    CHECK(strlen(d.layer[0].name) == LAYER_NAME - 1u);
    CHECK(doc_duplicate(&d) && strlen(d.layer[1].name) == LAYER_NAME - 1u && strstr(d.layer[1].name, " copy") != NULL);
    doc_end(&d);
}

/* A 2 x 1 document: opaque blue under red at half opacity. */
static struct document two_layers(void) {
    struct document d;
    CHECK(doc_begin(&d, 2, 1) && doc_add(&d, "blue") && doc_add(&d, "red"));
    d.layer[0].px[0] = d.layer[0].px[1] = BLUE;
    d.layer[1].px[0] = RED, d.layer[1].opacity = 50;
    return d;
}

static void test_what_is_seen(void) {
    struct document d = two_layers();
    uint32_t seen[2] = {0x11111111u, 0x22222222u};
    doc_composite(&d, (struct canvas_rect){0, 0, 1, 1}, seen);
    CHECK(seen[0] == 0xff80007fu && seen[1] == 0x22222222u); /* only the part asked for */
    doc_composite(&d, (struct canvas_rect){-5, -5, 100, 100}, seen);
    CHECK(seen[0] == 0xff80007fu && seen[1] == BLUE);
    d.layer[1].visible = false;
    doc_composite(&d, (struct canvas_rect){0, 0, 2, 1}, seen);
    CHECK(seen[0] == BLUE);
    d.layer[1].visible = true, d.layer[0].visible = false, d.layer[1].opacity = 100;
    doc_composite(&d, (struct canvas_rect){0, 0, 2, 1}, seen);
    CHECK(seen[0] == RED && seen[1] == 0u); /* see-through where no layer shows */
    doc_composite(&d, (struct canvas_rect){5, 5, 1, 1}, seen);
    doc_composite(&d, (struct canvas_rect){0, 0, 0, 0}, seen);
    CHECK(seen[0] == RED);
    doc_end(&d);
}

static void test_merge_and_flatten(void) {
    struct document d = two_layers(), e = two_layers();
    CHECK(doc_merge_down(&d) && d.count == 1 && d.active == 0 && strcmp(d.layer[0].name, "blue") == 0);
    CHECK(d.layer[0].px[0] == 0xff80007fu && d.layer[0].px[1] == BLUE && d.layer[0].opacity == LAYER_OPAQUE);
    CHECK(!doc_merge_down(&d));
    e.layer[0].visible = false; /* flattening keeps what is seen: the hidden layer is gone */
    CHECK(doc_flatten(&e) && e.count == 1 && e.width == 2 && e.height == 1 && strcmp(e.layer[0].name, "Background") == 0);
    CHECK(e.layer[0].px[0] == 0x80ff0000u && e.layer[0].px[1] == 0u && e.layer[0].visible);
    doc_end(&d), doc_end(&e);
}

static void test_a_copy_is_its_own(void) {
    struct document d = two_layers(), copy;
    CHECK(doc_copy(&copy, &d) && copy.count == 2 && copy.width == 2 && copy.layer[1].opacity == 50);
    CHECK(copy.layer[0].px != d.layer[0].px && copy.layer[1].px[0] == RED);
    copy.layer[0].px[0] = 0;
    CHECK(d.layer[0].px[0] == BLUE);
    doc_end(&d), doc_end(&copy);
}

static void test_clip(void) {
    struct canvas_rect r = doc_clip(10, 8, (struct canvas_rect){-3, 6, 6, 6});
    CHECK(r.x == 0 && r.y == 6 && r.w == 3 && r.h == 2);
    CHECK(doc_clip(10, 8, (struct canvas_rect){10, 0, 5, 5}).w == 0 && doc_clip(10, 8, (struct canvas_rect){2, 2, 0, 5}).w == 0);
    r = doc_clip(10, 8, (struct canvas_rect){INT32_MAX - 2, INT32_MAX - 2, INT32_MAX, INT32_MAX});
    CHECK(r.w == 0 && r.h == 0);
    r = doc_clip(10, 8, (struct canvas_rect){INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX});
    CHECK(r.w == 0 && r.h == 0);
}

int main(void) {
    RUN(test_alpha_at_an_opacity);
    RUN(test_opaque_and_see_through);
    RUN(test_half_and_half);
    RUN(test_blend_modes);
    RUN(test_premultiplied_made_straight);
    RUN(test_the_limits);
    RUN(test_layers_come_and_go);
    RUN(test_a_long_name_is_cut);
    RUN(test_what_is_seen);
    RUN(test_merge_and_flatten);
    RUN(test_a_copy_is_its_own);
    RUN(test_clip);
    return check_failures != 0;
}
