#include "list.h"

#include <string.h>

#include "effects.h"

#define TEXT_MOST 1024u /* bytes of one run of words, with its terminator, when replayed */

void canvas_list_init(struct canvas_list *l, struct canvas_item *items, uint32_t room, char *words,
                      uint32_t words_room) {
    *l = (struct canvas_list){.items = items, .room = room, .words = words, .words_room = words_room};
}

/* The next item, zeroed, or NULL (and one more dropped) when there is no room. */
static struct canvas_item *next(struct canvas_list *l, uint32_t kind, struct canvas_rect r, canvas_color color) {
    struct canvas_item *item;
    if (l->count >= l->room) {
        l->dropped++;
        return NULL;
    }
    item = &l->items[l->count++];
    *item = (struct canvas_item){.kind = kind, .rect = r, .color = color};
    return item;
}

void canvas_list_fill(struct canvas_list *l, struct canvas_rect r, canvas_color color) {
    (void)next(l, CANVAS_ITEM_FILL, r, color);
}

void canvas_list_fill_over(struct canvas_list *l, struct canvas_rect r, canvas_color color) {
    (void)next(l, CANVAS_ITEM_FILL_OVER, r, color);
}

void canvas_list_round_rect(struct canvas_list *l, struct canvas_rect r, int32_t radius, canvas_color color) {
    struct canvas_item *item = next(l, CANVAS_ITEM_ROUND_RECT, r, color);
    if (item != NULL) {
        item->value = radius;
    }
}

void canvas_list_triangle(struct canvas_list *l, const float xy[6], canvas_color color) {
    struct canvas_item *item = next(l, CANVAS_ITEM_TRIANGLE, (struct canvas_rect){0, 0, 0, 0}, color);
    if (item != NULL) {
        memcpy(item->points, xy, sizeof item->points);
    }
}

void canvas_list_text(struct canvas_list *l, uint32_t font, int32_t x, int32_t y, float px, const char *utf8,
                      canvas_color color) {
    size_t bytes = strlen(utf8);
    struct canvas_item *item;
    if (bytes >= TEXT_MOST || bytes > l->words_room - l->words_used) {
        l->dropped++;
        return;
    }
    item = next(l, CANVAS_ITEM_TEXT, (struct canvas_rect){x, y, 0, 0}, color);
    if (item != NULL) {
        item->value = (int32_t)font, item->px = px;
        item->text_at = l->words_used, item->text_bytes = (uint32_t)bytes;
        memcpy(l->words + l->words_used, utf8, bytes);
        l->words_used += (uint32_t)bytes;
    }
}

/* An item's words, copied out with a terminator, when they lie in the pool and its font is one of ours. */
static void replay_text(const struct canvas_list *l, const struct canvas_item *item, struct canvas *c,
                        const struct canvas_font *const *fonts, uint32_t font_count) {
    char words[TEXT_MOST];
    bool in_pool = item->text_bytes < TEXT_MOST && item->text_at <= l->words_used &&
                   item->text_bytes <= l->words_used - item->text_at;
    if (!in_pool || item->value < 0 || (uint32_t)item->value >= font_count || fonts[item->value] == NULL) {
        return;
    }
    memcpy(words, l->words + item->text_at, item->text_bytes);
    words[item->text_bytes] = '\0';
    (void)canvas_text(c, fonts[item->value], item->rect.x, item->rect.y, item->px, words, item->color);
}

void canvas_list_replay(const struct canvas_list *l, struct canvas *c, const struct canvas_font *const *fonts,
                        uint32_t font_count) {
    for (uint32_t i = 0; i < l->count; i++) {
        const struct canvas_item *item = &l->items[i];
        switch (item->kind) {
        case CANVAS_ITEM_FILL:
            canvas_fill(c, item->rect, item->color);
            break;
        case CANVAS_ITEM_FILL_OVER:
            canvas_fill_over(c, item->rect, item->color);
            break;
        case CANVAS_ITEM_ROUND_RECT:
            canvas_round_rect(c, item->rect, item->value, item->color);
            break;
        case CANVAS_ITEM_TRIANGLE:
            canvas_triangle(c, item->points, item->color);
            break;
        case CANVAS_ITEM_TEXT:
            replay_text(l, item, c, fonts, font_count);
            break;
        default: /* a kind this reader does not know: skipped */
            break;
        }
    }
}
