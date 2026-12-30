#include "cards.h"

#include <stdio.h>

#include "brush.h"
#include "look.h"
#include "lore.h"
#include "painting.h"

#define CARD_W 380
#define CARD_H 148
#define CARD_RISE 12u /* steps the end's card takes to come up into its place */

static const struct palette_rgb accent = {46, 204, 180};

/* Words drawn with their middle at `middle`. */
static void centred(struct canvas *c, const struct canvas_font *font, int32_t middle, int32_t y, float px, const char *words,
                    canvas_color colour) {
    (void)brush_text(c, font, middle - canvas_text_width(font, px, words) / 2, y, px, words, colour);
}

/* Two lines in the stage's ink with a shadow under them, so that they read on any sky. */
static void two_lines(struct canvas *c, const struct canvas_font *font, const char *name, const char *line, uint32_t ticks,
                      uint8_t alpha) {
    uint32_t turn;
    struct palette pal = painting_palette(ticks, &turn);
    canvas_color ink = brush_colour(pal.colour[PALETTE_INK], alpha), shade = canvas_rgba(10, 12, 30, (uint8_t)(alpha / 3));
    centred(c, font, PAINTING_W / 2 + 1, 47, 24.0f, name, shade);
    centred(c, font, PAINTING_W / 2, 46, 24.0f, name, ink);
    centred(c, font, PAINTING_W / 2 + 1, 71, 14.0f, line, shade);
    centred(c, font, PAINTING_W / 2, 70, 14.0f, line, ink);
}

void cards_stage_line(struct canvas *field, const struct canvas_font *font, uint32_t ticks) {
    uint32_t stage = lore_stage_at(ticks);
    uint8_t alpha = lore_line_alpha(ticks - lore_stage_start(stage));
    if (alpha != 0) {
        two_lines(field, font, lore_stage_name(stage), lore_stage_line(stage), ticks, alpha);
    }
}

void cards_title(struct canvas *field, const struct canvas_font *font) {
    two_lines(field, font, "Risky Birds", "A flock, the Wide Water, and one night to cross it.", 0, 255);
}

void cards_plate(struct canvas *field, const struct canvas_font *font, const char *words) {
    int32_t wide = canvas_text_width(font, 16.0f, words);
    struct canvas_rect plate = {(PAINTING_W - wide) / 2 - 16, 142, wide + 32, 36};
    brush_round(field, plate, 12, look_field(225));
    (void)brush_text(field, font, plate.x + 16, plate.y + 23, 16.0f, words, look_ink());
}

bool cards_is_a_new_best(uint32_t score, uint32_t best) {
    return score > best;
}

/* The card's lines: how far the flock got, the score as it counts up, the best, and what to press. */
static void end_lines(struct canvas *c, const struct canvas_font *font, const struct cards_end *end, int32_t top) {
    char epitaph[LORE_EPITAPH], score[32], best[48];
    const int32_t middle = PAINTING_W / 2;
    (void)lore_epitaph(lore_stage_at(end->run->ticks), 1u + end->run->followers, epitaph, sizeof epitaph);
    snprintf(score, sizeof score, "%u", end->scene->shown_score);
    if (cards_is_a_new_best(end->run->score, end->best)) {
        snprintf(best, sizeof best, "The best flight yet");
    } else {
        snprintf(best, sizeof best, "Best %u", end->best);
    }
    centred(c, font, middle, top + 32, 18.0f, epitaph, look_ink());
    brush_over(c, (struct canvas_rect){middle - 60, top + 44, 120, 2}, brush_colour(accent, 255));
    centred(c, font, middle, top + 84, 32.0f, score, look_ink());
    centred(c, font, middle, top + 108, 13.0f, best, look_grey());
    centred(c, font, middle, top + 132, 13.0f, "Space starts a new flight.", look_grey());
}

void cards_flight_end(struct canvas *field, const struct canvas_font *font, const struct cards_end *end) {
    uint32_t since = end->scene->settled, risen;
    int32_t top;
    if (!end->run->over || since < CARDS_END_AFTER) {
        return;
    }
    risen = since - CARDS_END_AFTER < CARD_RISE ? since - CARDS_END_AFTER : CARD_RISE;
    top = (PAINTING_H - CARD_H) / 2 - 20 + (int32_t)(CARD_RISE - risen) * 2;
    brush_round(field, (struct canvas_rect){(PAINTING_W - CARD_W) / 2, top, CARD_W, CARD_H}, 16,
                look_field((uint8_t)(110u + risen * 10u)));
    end_lines(field, font, end, top);
}

void cards_caption(struct canvas *field, const struct canvas_font *font, uint32_t scene, uint8_t alpha) {
    const char *leave = "Any key begins";
    uint32_t ticks = lore_stage_start(lore_scene_stage(scene)) + LORE_TURN;
    if (alpha != 255) {
        brush_over(field, (struct canvas_rect){0, 0, PAINTING_W, PAINTING_H}, canvas_rgba(12, 14, 34, (uint8_t)(255 - alpha)));
    }
    two_lines(field, font, lore_scene_title(scene), lore_scene_line(scene), ticks, alpha);
    (void)brush_text(field, font, PAINTING_W - canvas_text_width(font, 12.0f, leave) - 12, PAINTING_H - 10, 12.0f, leave,
                     canvas_rgba(255, 255, 255, 150));
}
