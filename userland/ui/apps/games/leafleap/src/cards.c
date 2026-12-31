#include "cards.h"

#include <stdio.h>

#include "effects.h"
#include "look.h"
#include "painting.h"

#define CARD_W 360
#define CARD_H 156
#define CARD_Y 236 /* under where Kip hangs from the parachute, over the outline's panel */
#define PLATE_PX 15.0f
#define PLATE_PAD 14

/* Words drawn with their middle at `middle`. */
static void centred(struct canvas *c, const struct canvas_font *font, int32_t middle, int32_t y, float px, const char *words,
                    canvas_color colour) {
    (void)canvas_text(c, font, middle - canvas_text_width(font, px, words) / 2, y, px, words, colour);
}

/* White words with a dark shade under them, so that they read on any sky. */
static void on_the_sky(struct canvas *c, const struct canvas_font *font, int32_t x, int32_t y, float px, const char *words) {
    (void)canvas_text(c, font, x + 1, y + 2, px, words, canvas_rgba(10, 20, 50, 110));
    (void)canvas_text(c, font, x, y, px, words, canvas_rgba(255, 255, 255, 255));
}

void cards_title(struct canvas *field, const struct canvas_font *font) {
    static const char name[] = "Leafleap", line[] = "Help Kip the quokka up the beanstalk.";
    on_the_sky(field, font, (PAINTING_W - canvas_text_width(font, 46.0f, name)) / 2, 150, 46.0f, name);
    on_the_sky(field, font, (PAINTING_W - canvas_text_width(font, 16.0f, line)) / 2, 180, 16.0f, line);
}

void cards_height(struct canvas *field, const struct canvas_font *font, uint32_t reached) {
    char words[24];
    if (reached == 0) {
        return;
    }
    snprintf(words, sizeof words, "Leaf %u", (unsigned)reached);
    on_the_sky(field, font, 16, 84, 22.0f, words);
}

void cards_plate(struct canvas *field, const struct canvas_font *font, int32_t y, const char *words) {
    int32_t room = PAINTING_W - 2 * PLATE_PAD - 16, wide;
    float px = PLATE_PX;
    struct canvas_rect plate;
    if (words == NULL || words[0] == '\0') {
        return;
    }
    wide = canvas_text_width(font, px, words);
    px = wide > room ? px * (float)room / (float)wide : px;
    wide = canvas_text_width(font, px, words);
    plate = (struct canvas_rect){(PAINTING_W - wide) / 2 - PLATE_PAD, y, wide + 2 * PLATE_PAD, 34};
    canvas_round_rect(field, plate, 12, look_field(232));
    (void)canvas_text(field, font, plate.x + PLATE_PAD, plate.y + 22, px, words, look_ink());
}

bool cards_is_a_new_best(uint32_t reached, uint32_t best) {
    return reached > best;
}

void cards_end(struct canvas *field, const struct canvas_font *font, const struct leafleap *g, uint32_t best) {
    struct canvas_rect card = {(PAINTING_W - CARD_W) / 2, CARD_Y, CARD_W, CARD_H};
    const int32_t middle = PAINTING_W / 2;
    char height[32], kept[48];
    if (!g->over || g->over_steps < CARDS_END_AFTER) {
        return;
    }
    snprintf(height, sizeof height, "Leaf %u", (unsigned)g->reached);
    if (cards_is_a_new_best(g->reached, best)) {
        snprintf(kept, sizeof kept, "The highest climb yet!");
    } else {
        snprintf(kept, sizeof kept, "The highest climb so far: leaf %u", (unsigned)best);
    }
    canvas_round_rect(field, card, 16, look_field(236));
    centred(field, font, middle, card.y + 30, 15.0f, "Kip floated back down to the meadow.", look_grey());
    centred(field, font, middle, card.y + 78, 40.0f, height, look_ink());
    centred(field, font, middle, card.y + 106, 15.0f, kept, canvas_rgba(30, 150, 110, 255));
    centred(field, font, middle, card.y + 136, 15.0f, "Jump, or press Space, to climb again.", look_ink());
}
