/* render_shots: not a test, a way to look. It draws the window as it
 * would be on the board into a canvas in memory and writes PNG files to the
 * folder given on the command line:
 *
 *   window_lesson.png   the whole window, a lesson open, the tutor speaking
 *   window_c_like.png   the same in the C-like style, a program in the editor
 *   field_house.png     the field after the house task's model answer
 *   field_finale.png    the last lesson's picture
 *   lesson_list.png     the lesson list
 *   help.png            the help page
 *   tutor_faces.png     the tutor's three faces
 *
 * Run from the repository's root (the fonts are read from third_party). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "app_parts.h"
#include "layout.h"
#include "lessons.h"
#include "menus.h"
#include "png.h"
#include "quokka.h"
#include "view.h"

static struct app app;
static struct canvas window;
static struct view view;
static struct ui_menu menu;
static struct canvas_font font, mono;
static const char *folder;
static uint64_t ticks;

/* A clock that goes forty milliseconds on with every look at it: a run finishes without waiting. */
static uint64_t clock_ms(void) {
    return ticks += 40;
}

static bool load(struct canvas_font *f, const char *path) {
    static uint8_t bytes[2][2 << 20];
    static int loaded;
    FILE *file = fopen(path, "rb");
    size_t n = file != NULL ? fread(bytes[loaded], 1, sizeof bytes[0], file) : 0;
    if (file != NULL) {
        fclose(file);
    }
    return n > 0 && canvas_font_load(f, bytes[loaded++], n) == 0;
}

/* The window on a backdrop like the desktop's glass, written as a file. */
static void shoot(const char *name) {
    char path[512];
    view_draw(&view, &app, &window);
    for (int32_t i = 0; i < LAYOUT_W * LAYOUT_H; i++) {
        window.px[i] = canvas_over(window.px[i], i < LAYOUT_W * 24 ? 0xffc9d3deu : 0xffe9eef3u);
    }
    snprintf(path, sizeof path, "%s/%s", folder, name);
    printf("%s %s\n", png_save(&window, path) == 0 ? "wrote" : "FAILED", path);
}

static void shoot_field(const char *name) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    printf("%s %s\n", png_save(&app.frame, path) == 0 ? "wrote" : "FAILED", path);
}

/* The run in hand carried on until it ends. */
static void finish_run(void) {
    for (int turns = 0; turns < 200000 && (app.running || app.walking); turns++) {
        app_tick(&app);
    }
}

static void press(enum layout_part part, uint32_t index) {
    struct canvas_rect box = layout_box(part, index);
    (void)app_press(&app, box.x + box.w / 2, box.y + box.h / 2);
}

/* A lesson's model answer typed into the editor and run. */
static void run_model(enum logo_style style, uint32_t lesson) {
    const char *model = lessons_get(style, lesson)->in[style].model;
    textarea_set(&app.editor, model, (uint32_t)strlen(model));
    (void)app_command(&app, DO_RUN);
    finish_run();
}

static void shoot_faces(void) {
    char path[512];
    canvas_fill(&window, (struct canvas_rect){0, 0, LAYOUT_W, LAYOUT_H}, 0xfffff8eau);
    for (int face = 0; face < FACES; face++) {
        quokka_draw(&window, (struct canvas_rect){40 + face * 380, 20, 340, LAYOUT_H - 40}, (enum tutor_face)face);
    }
    snprintf(path, sizeof path, "%s/tutor_faces.png", folder);
    printf("%s %s\n", png_save(&window, path) == 0 ? "wrote" : "FAILED", path);
}

/* The first lesson with the tutor speaking and its example run, then the house task solved. */
static void shoot_the_lessons(void) {
    (void)app_command(&app, DO_GRID);
    press(PART_TUTOR_BUTTON, 1);
    press(PART_TUTOR_BUTTON, 2);
    finish_run();
    shoot("window_lesson.png");
    (void)app_command(&app, DO_GRID);
    app_open_lesson(&app, 11);
    press(PART_TUTOR_BUTTON, 1), press(PART_TUTOR_BUTTON, 1), press(PART_TUTOR_BUTTON, 1);
    run_model(STYLE_CLASSIC, 11);
    shoot("window_house_solved.png");
    shoot_field("field_house.png");
}

/* The C-like style: the last lesson solved, then a task answered wrongly and checked. */
static void shoot_the_c_like_style(void) {
    static const char *const open_square = "for (int i = 0; i < 3; i++) {\n  move_turtle(120);\n  turn_right(90);\n}";
    (void)app_command(&app, DO_STYLE_C);
    app_open_lesson(&app, 19);
    press(PART_TUTOR_BUTTON, 1), press(PART_TUTOR_BUTTON, 1), press(PART_TUTOR_BUTTON, 1);
    run_model(STYLE_C, 19);
    shoot("window_c_like.png");
    shoot_field("field_finale.png");
    app_open_lesson(&app, 5);
    press(PART_TUTOR_BUTTON, 1), press(PART_TUTOR_BUTTON, 1), press(PART_TUTOR_BUTTON, 1);
    textarea_set(&app.editor, open_square, (uint32_t)strlen(open_square));
    (void)app_command(&app, DO_RUN);
    finish_run();
    press(PART_TUTOR_BUTTON, 2);
    shoot("window_puzzled.png");
}

/* The lesson list and the help page of each style. */
static void shoot_the_cards(void) {
    (void)app_command(&app, DO_LESSONS);
    shoot("lesson_list.png");
    (void)app_key(&app, 0xff1bu, true);
    (void)app_command(&app, DO_HELP);
    shoot("help.png");
    (void)app_command(&app, DO_STYLE_CLASSIC);
    (void)app_command(&app, DO_HELP);
    shoot("help_classic.png");
}

int main(int argc, char **argv) {
    folder = argc > 1 ? argv[1] : ".";
    window = (struct canvas){malloc((size_t)LAYOUT_W * LAYOUT_H * 4u), LAYOUT_W, LAYOUT_H, LAYOUT_W};
    if (window.px == NULL || !load(&font, "third_party/fonts/inter/Inter-Medium.ttf") ||
        !load(&mono, "third_party/fonts/go/Go-Mono.ttf") || !app_begin(&app, NULL, clock_ms)) {
        fprintf(stderr, "render_shots: no fonts (run from the repository's root) or no memory\n");
        return 1;
    }
    menus_begin(&menu, &font, 24);
    (void)view_begin(&view, &font, &mono, &menu);
    app.speed = SPEED_AT_ONCE;

    shoot_the_lessons();
    shoot_the_c_like_style();
    shoot_the_cards();
    shoot_faces();
    return 0;
}
