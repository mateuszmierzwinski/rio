/* view: the window's picture drawn into a canvas in memory, with the
 * system's fonts: every part shows, the field's part alone is shown again
 * while the turtle walks, and a card lies over the rest. */
#include "view.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_parts.h"
#include "check.h"
#include "keys.h"
#include "layout.h"
#include "menus.h"

static struct app app;
static struct view view;
static struct ui_menu menu;
static struct canvas_font font, mono;
static uint32_t *px, *before;
static struct canvas window;
static uint64_t now;

static uint64_t clock_ms(void) {
    return ++now;
}

static bool load(struct canvas_font *f, const char *path, uint8_t *bytes, size_t room) {
    FILE *file = fopen(path, "rb");
    size_t n = file != NULL ? fread(bytes, 1, room, file) : 0;
    if (file != NULL) {
        fclose(file);
    }
    return n > 0 && canvas_font_load(f, bytes, n) == 0;
}

static void draw(void) {
    view_draw(&view, &app, &window);
}

static void finish(void) {
    for (int ticks = 0; ticks < 300000 && (app.running || app.walking); ticks++) {
        app_tick(&app);
    }
}

/* How many pixels of a part of the window are not `colour`. */
static uint32_t others(struct canvas_rect r, uint32_t colour) {
    uint32_t n = 0;
    for (int32_t y = r.y; y < r.y + r.h; y++) {
        for (int32_t x = r.x; x < r.x + r.w; x++) {
            n += px[y * LAYOUT_W + x] != colour ? 1u : 0u;
        }
    }
    return n;
}

/* How many pixels of the window differ from the copy kept, outside `but`. */
static uint32_t changed_outside(struct canvas_rect but) {
    uint32_t n = 0;
    for (int32_t y = 0; y < LAYOUT_H; y++) {
        for (int32_t x = 0; x < LAYOUT_W; x++) {
            bool in = x >= but.x && x < but.x + but.w && y >= but.y && y < but.y + but.h;
            n += !in && px[y * LAYOUT_W + x] != before[y * LAYOUT_W + x] ? 1u : 0u;
        }
    }
    return n;
}

static void keep(void) {
    memcpy(before, px, (size_t)LAYOUT_W * LAYOUT_H * 4u);
}

static void test_every_part_shows(void) {
    struct canvas_rect field = layout_box(PART_FIELD, 0);
    draw();
    CHECK(!app.stale);
    CHECK(others(layout_bubble(), 0xffffffffu) > 300u);                       /* the tutor's words */
    CHECK(others(layout_portrait(), 0xfffff8eau) > 5000u);                    /* Quill */
    CHECK(others(layout_title(), 0xfffff8eau) > 100u);                        /* the lesson's name */
    CHECK(others(layout_box(PART_RUN, 0), 0) > 500u && others(layout_box(PART_SPEED, 1), 0) > 500u);
    CHECK(others(layout_box(PART_LOG, 0), 0) > 1000u);                        /* the welcome */
    CHECK(others((struct canvas_rect){0, 24, LAYOUT_W, 24}, 0) > 200u);       /* the menu bar */
    CHECK(px[(field.y + 5) * LAYOUT_W + field.x + 5] == 0xffffffffu);         /* the field's paper */
    CHECK(others((struct canvas_rect){field.x + 300, field.y + 180, 40, 40}, 0xffffffffu) > 200u); /* the turtle, at home */
    CHECK(others((struct canvas_rect){0, 0, LAYOUT_W, 24}, 0) == 0);          /* the tab's rows are the desktop's */
}

static void test_the_field_alone_is_shown_again(void) {
    struct canvas_rect field = layout_box(PART_FIELD, 0), changed;
    draw();
    keep();
    (void)app_command(&app, DO_SPEED + SPEED_AT_ONCE);
    app.stale = false;
    (void)cmdline_key(&app.line, 'f'), (void)cmdline_key(&app.line, 'd'), (void)cmdline_key(&app.line, ' ');
    (void)cmdline_key(&app.line, '9'), (void)cmdline_key(&app.line, '0');
    (void)app_key(&app, KEY_RETURN, true);
    finish();
    CHECK(app.field_stale.w > 0);
    changed = view_draw_field(&view, &app, &window);
    CHECK(changed.w > 0 && changed.x >= field.x && changed.y >= field.y && changed.x + changed.w <= field.x + field.w);
    CHECK(changed.y + changed.h <= field.y + field.h && changed.w < field.w / 2); /* a part of the field, not all of it */
    CHECK(changed_outside(changed) == 0);
    CHECK(px[(field.y + 200 - 45) * LAYOUT_W + field.x + 320] == 0xff1c1c1cu);    /* the line it drew */
    CHECK(app.field_stale.w == 0 && view_draw_field(&view, &app, &window).w == 0);  /* nothing more to show */
}

static void test_the_portrait_is_made_only_when_the_face_changes(void) {
    draw();
    CHECK(view.portrait_face == (int)app.tutor.face);
    view.portrait.px[0] = 0x12345678u;
    draw();
    CHECK(view.portrait.px[0] == 0x12345678u); /* kept, not drawn again */
    app.tutor.face = FACE_CHEERING;
    draw();
    CHECK(view.portrait.px[0] == 0xfffff8eau && view.portrait_face == FACE_CHEERING);
}

static void test_cards_lie_over_the_window(void) {
    struct canvas_rect card = layout_card(true);
    draw();
    keep();
    (void)app_command(&app, DO_LESSONS);
    draw();
    CHECK(px[(card.y + 30) * LAYOUT_W + card.x + 400] == 0xfffff8eau && changed_outside(card) > 100000u); /* the rest is dimmed */
    CHECK(others(layout_card_part(true, PART_CARD_LESSON, 0), 0xffffffffu) > 200u);
    (void)app_command(&app, DO_HELP);
    draw();
    CHECK(others((struct canvas_rect){card.x + 20, card.y + 60, 400, 400}, 0xfffff8eau) > 3000u);
    (void)app_command(&app, DO_STYLE_C), (void)app_command(&app, DO_HELP);
    draw();
    CHECK(others((struct canvas_rect){card.x + 20, card.y + 60, 400, 400}, 0xfffff8eau) > 3000u);
    app_ask(&app, PENDING_NEW, "A question?");
    draw();
    CHECK(others(layout_card_part(false, PART_CARD_ANSWER, 0), 0xfffff8eau) > 500u);
    (void)app_key(&app, KEY_ESCAPE, true);
}

static void test_long_texts_stay_in_their_boxes(void) {
    char line[400];
    struct canvas_rect editor = layout_box(PART_EDITOR, 0);
    memset(line, 'W', sizeof line - 1u);
    line[sizeof line - 1u] = '\0';
    textarea_set(&app.editor, line, sizeof line - 1u);
    cmdline_set(&app.line, line);
    logbook_add(&app.log, LOGBOOK_ERROR, line);
    app.focus = FOCUS_EDITOR;
    draw();
    keep();
    CHECK(others((struct canvas_rect){editor.x + editor.w, editor.y + 4, LAYOUT_W - editor.x - editor.w, 20}, 0) == 0);
    CHECK(others((struct canvas_rect){0, editor.y, 8, 200}, 0) == 0);
}

static void test_with_no_menu_and_one_font(void) {
    struct view plain;
    CHECK(view_begin(&plain, &font, NULL, NULL) && plain.mono == &font);
    view_draw(&plain, &app, &window);
    CHECK(others((struct canvas_rect){0, 24, LAYOUT_W, 24}, 0) == 0);
    view_end(&plain);
}

int main(void) {
    static uint8_t bytes[2][2 << 20];
    px = calloc((size_t)LAYOUT_W * LAYOUT_H, 4u), before = calloc((size_t)LAYOUT_W * LAYOUT_H, 4u);
    window = (struct canvas){px, LAYOUT_W, LAYOUT_H, LAYOUT_W};
    CHECK(px != NULL && before != NULL);
    CHECK(load(&font, "third_party/fonts/inter/Inter-Medium.ttf", bytes[0], sizeof bytes[0]));
    CHECK(load(&mono, "third_party/fonts/go/Go-Mono.ttf", bytes[1], sizeof bytes[1]));
    CHECK(app_begin(&app, NULL, clock_ms));
    menus_begin(&menu, &font, 24);
    CHECK(view_begin(&view, &font, &mono, &menu));
    RUN(test_every_part_shows);
    RUN(test_the_field_alone_is_shown_again);
    RUN(test_the_portrait_is_made_only_when_the_face_changes);
    RUN(test_cards_lie_over_the_window);
    RUN(test_long_texts_stay_in_their_boxes);
    RUN(test_with_no_menu_and_one_font);
    view_end(&view);
    app_end(&app);
    return check_failures != 0;
}
