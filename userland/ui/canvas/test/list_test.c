/* A list replayed is what the calls would have drawn, and a list from a
 * program that means harm draws what is sound in it and nothing else. */
#include "list.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "effects.h"

#define W 320
#define H 200

static uint8_t *ttf;
static size_t ttf_bytes;
static struct canvas_font font;
static const struct canvas_font *fonts[1];

static void load_the_go_font(void) {
    FILE *f = fopen("third_party/fonts/go/Go-Regular.ttf", "rb");
    if (f == NULL || fseek(f, 0, SEEK_END) != 0) {
        fprintf(stderr, "list_test: no Go-Regular.ttf\n");
        exit(1);
    }
    ttf_bytes = (size_t)ftell(f);
    rewind(f);
    ttf = malloc(ttf_bytes);
    ttf_bytes = fread(ttf, 1, ttf_bytes, f);
    fclose(f);
    if (canvas_font_load(&font, ttf, ttf_bytes) != 0) {
        exit(1);
    }
    (void)canvas_font_is(&font, "third_party/fonts/go/Go-Regular.ttf");
    fonts[0] = &font;
}

static struct canvas a_canvas(void) {
    struct canvas c = {calloc((size_t)W * H, sizeof(uint32_t)), W, H, W};
    return c;
}

static const float corners[6] = {200.5f, 20.0f, 260.0f, 90.25f, 180.0f, 110.0f};

/* A window as a program draws one: a ground, a bar, buttons, an arrow, words. */
static void test_a_replayed_list_is_the_drawing(void) {
    struct canvas direct = a_canvas(), replayed = a_canvas();
    struct canvas_item items[16];
    char words[256];
    struct canvas_list l;
    canvas_list_init(&l, items, 16, words, sizeof words);

    canvas_fill(&direct, (struct canvas_rect){0, 0, W, H}, canvas_rgba(240, 240, 244, 255));
    canvas_fill_over(&direct, (struct canvas_rect){0, 0, W, 28}, canvas_rgba(20, 60, 160, 128));
    canvas_round_rect(&direct, (struct canvas_rect){12, 40, 120, 36}, 9, canvas_rgba(52, 120, 246, 255));
    canvas_round_rect(&direct, (struct canvas_rect){-10, 150, 90, 70}, 40, canvas_rgba(200, 30, 30, 200));
    canvas_triangle(&direct, corners, canvas_rgba(10, 10, 10, 255));
    (void)canvas_text(&direct, &font, 24, 63, 15.0f, "Open \xc5\xbb\xc3\xb3\xc5\x82w", canvas_rgba(255, 255, 255, 255));
    (void)canvas_text(&direct, &font, 150, 180, 22.5f, "RIO", canvas_rgba(0, 0, 0, 180));

    canvas_list_fill(&l, (struct canvas_rect){0, 0, W, H}, canvas_rgba(240, 240, 244, 255));
    canvas_list_fill_over(&l, (struct canvas_rect){0, 0, W, 28}, canvas_rgba(20, 60, 160, 128));
    canvas_list_round_rect(&l, (struct canvas_rect){12, 40, 120, 36}, 9, canvas_rgba(52, 120, 246, 255));
    canvas_list_round_rect(&l, (struct canvas_rect){-10, 150, 90, 70}, 40, canvas_rgba(200, 30, 30, 200));
    canvas_list_triangle(&l, corners, canvas_rgba(10, 10, 10, 255));
    canvas_list_text(&l, 0, 24, 63, 15.0f, "Open \xc5\xbb\xc3\xb3\xc5\x82w", canvas_rgba(255, 255, 255, 255));
    canvas_list_text(&l, 0, 150, 180, 22.5f, "RIO", canvas_rgba(0, 0, 0, 180));
    canvas_list_replay(&l, &replayed, fonts, 1);

    CHECK(l.count == 7 && l.dropped == 0);
    CHECK(memcmp(direct.px, replayed.px, (size_t)W * H * sizeof(uint32_t)) == 0);
    CHECK(canvas_get(&replayed, 60, 55) != canvas_get(&replayed, 5, 100)); /* something was drawn */
    free(direct.px), free(replayed.px);
}

/* A program that draws as before says its list as it goes: on the window, on a part of it (cut to
 * the part, placed where the part lies), a rounded rectangle once and not as its rows, an opaque fill
 * over as one item; and what is drawn on another canvas is not said. The said list replays to the
 * picture that was drawn. */
static void test_drawing_says_its_list(void) {
    struct canvas window = a_canvas(), replayed = a_canvas(), elsewhere = a_canvas();
    struct canvas part = {window.px + 60 * W + 40, 200, 90, W};
    struct canvas_item items[32];
    char words[256];
    struct canvas_list l;
    canvas_list_init(&l, items, 32, words, sizeof words);
    canvas_saying(&l, &window);
    canvas_fill(&window, (struct canvas_rect){0, 0, W, H}, canvas_rgba(240, 240, 244, 255));
    canvas_fill_over(&window, (struct canvas_rect){0, 0, W, 28}, canvas_rgba(20, 60, 160, 255)); /* opaque: one item */
    canvas_round_rect(&window, (struct canvas_rect){12, 40, 120, 36}, 9, canvas_rgba(52, 120, 246, 200));
    canvas_fill(&part, (struct canvas_rect){-20, -20, 400, 400}, canvas_rgba(255, 255, 255, 255)); /* cut to the part */
    canvas_round_rect(&part, (struct canvas_rect){150, 10, 120, 60}, 20, canvas_rgba(200, 30, 30, 255)); /* runs off it */
    (void)canvas_text(&part, &font, 8, 40, 18.0f, "cut to the part, however long it is", canvas_rgba(0, 0, 0, 255));
    canvas_triangle(&window, corners, canvas_rgba(10, 10, 10, 255));
    canvas_fill(&elsewhere, (struct canvas_rect){0, 0, 10, 10}, 0xffffffffu);
    canvas_saying(NULL, NULL);
    canvas_fill(&window, (struct canvas_rect){300, 190, 5, 5}, canvas_rgba(240, 240, 244, 255)); /* said to nobody; the same colour */

    CHECK(l.count == 7 && l.dropped == 0);
    CHECK(items[2].kind == CANVAS_ITEM_ROUND_RECT && items[3].kind == CANVAS_ITEM_FILL);
    CHECK(items[3].clip.x == 40 && items[3].clip.y == 60 && items[3].clip.w == 200 && items[3].rect.x == 20);
    CHECK(items[5].kind == CANVAS_ITEM_TEXT && items[5].rect.x == 48 && items[5].rect.y == 100);
    canvas_list_replay(&l, &replayed, fonts, 1);
    CHECK(memcmp(window.px, replayed.px, (size_t)W * H * sizeof(uint32_t)) == 0);
    free(window.px), free(replayed.px), free(elsewhere.px);
}

/* Said and not drawn: the list is the same, the calls answer the same, and no pixel of the window is
 * touched; a canvas that is not the window's is drawn as ever. */
static void test_said_only_draws_nothing(void) {
    struct canvas window = a_canvas(), elsewhere = a_canvas(), drawn = a_canvas();
    struct canvas_item items[16], items2[16];
    char words[128], words2[128];
    struct canvas_list l, l2;
    int32_t end, end2;
    canvas_list_init(&l, items, 16, words, sizeof words);
    canvas_list_init(&l2, items2, 16, words2, sizeof words2);
    canvas_saying(&l2, &drawn);
    canvas_fill(&drawn, (struct canvas_rect){0, 0, W, H}, canvas_rgba(240, 240, 244, 255));
    canvas_round_rect(&drawn, (struct canvas_rect){12, 40, 120, 36}, 9, canvas_rgba(52, 120, 246, 255));
    end2 = canvas_text(&drawn, &font, 24, 63, 15.0f, "Open", canvas_rgba(255, 255, 255, 255));
    canvas_saying(&l, &window);
    canvas_saying_only(true);
    canvas_fill(&window, (struct canvas_rect){0, 0, W, H}, canvas_rgba(240, 240, 244, 255));
    canvas_round_rect(&window, (struct canvas_rect){12, 40, 120, 36}, 9, canvas_rgba(52, 120, 246, 255));
    canvas_triangle(&window, corners, canvas_rgba(10, 10, 10, 255));
    end = canvas_text(&window, &font, 24, 63, 15.0f, "Open", canvas_rgba(255, 255, 255, 255));
    canvas_fill(&elsewhere, (struct canvas_rect){0, 0, 10, 10}, 0xffffffffu);
    canvas_saying(NULL, NULL);
    CHECK(l.count == 4 && l.dropped == 0 && end == end2);
    CHECK(memcmp(&items[0], &items2[0], sizeof items[0]) == 0 && memcmp(&items[1], &items2[1], sizeof items[1]) == 0);
    for (int i = 0; i < W * H; i++) {
        if (window.px[i] != 0u) {
            CHECK(window.px[i] == 0u);
            break;
        }
    }
    CHECK(elsewhere.px[0] == 0xffffffffu);
    canvas_fill(&window, (struct canvas_rect){0, 0, 1, 1}, 0xff010203u); /* the saying over: drawn again */
    CHECK(window.px[0] == 0xff010203u);
    free(window.px), free(elsewhere.px), free(drawn.px);
}

/* A picture with nothing see-through, copied in, is said as the window's own pixels and drawn even
 * when the rest is only said; a replay into that window leaves it where it is. */
static void test_a_picture_is_the_windows_own_pixels(void) {
    struct canvas window = a_canvas(), picture = a_canvas();
    struct canvas_item items[4];
    struct canvas_list l;
    canvas_fill(&picture, (struct canvas_rect){0, 0, 8, 6}, 0xff336699u);
    canvas_list_init(&l, items, 4, NULL, 0);
    canvas_saying(&l, &window);
    canvas_saying_only(true);
    canvas_fill(&window, (struct canvas_rect){0, 0, W, H}, 0xfff0f0f4u);
    canvas_copy(&window, 20, 10, &picture, (struct canvas_rect){0, 0, 8, 6});
    canvas_draw(&window, 40, 10, &picture, (struct canvas_rect){0, 0, 8, 6}, 255);
    canvas_saying(NULL, NULL);
    CHECK(l.count == 3 && l.dropped == 0 && canvas_list_has_pixels(&l));
    CHECK(items[1].kind == CANVAS_ITEM_PIXELS && items[1].rect.x == 20 && items[1].rect.y == 10 && items[1].rect.w == 8 &&
          items[1].rect.h == 6);
    CHECK(canvas_get(&window, 21, 11) == 0xff336699u && canvas_get(&window, 41, 11) == 0xff336699u);
    CHECK(canvas_get(&window, 2, 2) != 0xfff0f0f4u); /* the fill was only said */
    canvas_list_replay(&l, &window, fonts, 1);
    CHECK(canvas_get(&window, 2, 2) == 0xfff0f0f4u && canvas_get(&window, 19, 10) == 0xfff0f0f4u);
    CHECK(canvas_get(&window, 20, 10) == 0xff336699u && canvas_get(&window, 27, 15) == 0xff336699u);
    CHECK(canvas_get(&window, 28, 15) == 0xfff0f0f4u && canvas_get(&window, 47, 15) == 0xff336699u);
    free(window.px), free(picture.px);
}

/* Words on a grid: said with their pitch, replayed to the same pixels, each character where the grid puts it. */
static void test_pitched_words(void) {
    struct canvas window = a_canvas(), again = a_canvas(), lone = a_canvas();
    struct canvas_item items[4];
    char words[32];
    struct canvas_list l;
    canvas_list_init(&l, items, 4, words, sizeof words);
    canvas_saying(&l, &window);
    CHECK(canvas_text_pitched(&window, &font, 10, 40, 16.0f, 11, "il", 0xff102030u) == 32);
    canvas_saying(NULL, NULL);
    CHECK(l.count == 1 && l.dropped == 0 && items[0].rect.w == 11 && items[0].rect.x == 10);
    canvas_list_replay(&l, &again, fonts, 1);
    CHECK(memcmp(window.px, again.px, (size_t)W * H * sizeof *window.px) == 0);
    (void)canvas_text(&lone, &font, 21, 40, 16.0f, "l", 0xff102030u); /* the second character alone, at its cell */
    for (int y = 0; y < H; y++) {
        for (int x = 21; x < 32; x++) {
            if (canvas_get(&lone, x, y) != canvas_get(&window, x, y)) {
                CHECK(canvas_get(&lone, x, y) == canvas_get(&window, x, y));
                y = H;
                break;
            }
        }
    }
    free(window.px), free(again.px), free(lone.px);
}

/* Drawing a list has no item for makes the list say it is not the whole of the window. */
static void test_what_cannot_be_said_is_counted(void) {
    struct canvas window = a_canvas(), picture = a_canvas(), elsewhere = a_canvas();
    struct canvas_item items[8];
    char words[32];
    struct canvas_list l;
    canvas_list_init(&l, items, 8, words, sizeof words);
    canvas_saying(&l, &window);
    canvas_copy(&elsewhere, 0, 0, &picture, (struct canvas_rect){0, 0, 8, 8}); /* not the window: nothing to say */
    CHECK(l.dropped == 0);
    canvas_copy(&window, 0, 0, &picture, (struct canvas_rect){0, 0, 8, 8});
    canvas_scale(&window, (struct canvas_rect){0, 0, 16, 16}, &picture, (struct canvas_rect){0, 0, 8, 8});
    (void)canvas_shadow(&window, (struct canvas_rect){20, 20, 30, 30}, 4, 3, 0x80000000u);
    CHECK(l.dropped >= 3 && l.count == 0);
    canvas_saying_only(true);
    picture.px[0] = 0x80112233u; /* see-through: not a picture that is itself whatever lies under it */
    canvas_copy(&window, 40, 40, &picture, (struct canvas_rect){0, 0, 1, 1}); /* said only: not drawn either */
    CHECK(canvas_get(&window, 40, 40) != 0x80112233u);
    canvas_saying(NULL, NULL);
    free(window.px), free(picture.px), free(elsewhere.px);
}

/* What finds no room is counted, never written past the end, and the rest stands. */
static void test_a_full_list_drops_and_says_so(void) {
    struct canvas_item items[2];
    char words[4];
    struct canvas_list l;
    canvas_list_init(&l, items, 2, words, sizeof words);
    canvas_list_text(&l, 0, 0, 10, 12.0f, "four", 0xff000000u);
    canvas_list_text(&l, 0, 0, 10, 12.0f, "x", 0xff000000u); /* no room in the pool */
    canvas_list_fill(&l, (struct canvas_rect){0, 0, 1, 1}, 0xffffffffu);
    canvas_list_fill(&l, (struct canvas_rect){0, 0, 1, 1}, 0xffffffffu); /* no room in the list */
    CHECK(l.count == 2 && l.dropped == 2 && l.words_used == 4);
    canvas_list_init(&l, items, 2, words, sizeof words);
    canvas_list_text(&l, CANVAS_FONTS, 0, 10, 12.0f, "x", 0xff000000u); /* a font that is not the system's is not said */
    CHECK(l.count == 0 && l.dropped == 1);
}

/* A list as another program might send it: kinds that are none, words outside the pool, fonts that are
 * not ours, a size that is no number. The sound item among them is drawn; nothing else is touched. */
static void test_a_hostile_list_draws_only_what_is_sound(void) {
    struct canvas c = a_canvas(), expected = a_canvas();
    char words[8] = "abcdefg";
    struct canvas_item items[7] = {
        {.kind = 0},
        {.kind = 99, .rect = {0, 0, W, H}, .color = 0xffffffffu},
        {.kind = CANVAS_ITEM_TEXT, .rect = {5, 50, 0, 0}, .color = 0xffffffffu, .value = 0, .px = 14.0f, .text_at = 6, .text_bytes = 400},
        {.kind = CANVAS_ITEM_TEXT, .rect = {5, 50, 0, 0}, .color = 0xffffffffu, .value = 0, .px = 14.0f, .text_at = 0xfffffff0u, .text_bytes = 0x20},
        {.kind = CANVAS_ITEM_TEXT, .rect = {5, 50, 0, 0}, .color = 0xffffffffu, .value = 7, .px = 14.0f, .text_at = 0, .text_bytes = 3},
        {.kind = CANVAS_ITEM_TEXT, .rect = {5, 50, 0, 0}, .color = 0xffffffffu, .value = -1, .px = 14.0f, .text_at = 0, .text_bytes = 3},
        {.kind = CANVAS_ITEM_ROUND_RECT, .rect = {-2000000000, -2000000000, 2000000000, 2000000000}, .color = 0xff102030u, .value = 2000000000},
    };
    struct canvas_list l = {.items = items, .count = 7, .room = 7, .words = words, .words_used = 7, .words_room = 8};
    canvas_round_rect(&expected, items[6].rect, items[6].value, items[6].color);
    canvas_list_replay(&l, &c, fonts, 1);
    CHECK(memcmp(c.px, expected.px, (size_t)W * H * sizeof(uint32_t)) == 0);
    free(c.px), free(expected.px);
}

int main(void) {
    load_the_go_font();
    RUN(test_a_replayed_list_is_the_drawing);
    RUN(test_drawing_says_its_list);
    RUN(test_said_only_draws_nothing);
    RUN(test_what_cannot_be_said_is_counted);
    RUN(test_pitched_words);
    RUN(test_a_picture_is_the_windows_own_pixels);
    RUN(test_a_full_list_drops_and_says_so);
    RUN(test_a_hostile_list_draws_only_what_is_sound);
    canvas_font_free(&font);
    free(ttf);
    return check_failures != 0;
}
