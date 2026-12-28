#include "list.h"

#include <stdlib.h>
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

void canvas_list_pixels(struct canvas_list *l, struct canvas_rect r) {
    (void)next(l, CANVAS_ITEM_PIXELS, r, 0);
}

bool canvas_list_has_pixels(const struct canvas_list *l) {
    for (uint32_t i = 0; i < l->count; i++) {
        if (l->items[i].kind == CANVAS_ITEM_PIXELS) {
            return true;
        }
    }
    return false;
}

void canvas_list_text(struct canvas_list *l, uint32_t font, int32_t x, int32_t y, float px, const char *utf8,
                      canvas_color color) {
    canvas_list_text_pitched(l, font, x, y, px, 0, utf8, color);
}

void canvas_list_text_pitched(struct canvas_list *l, uint32_t font, int32_t x, int32_t y, float px, int32_t pitch,
                              const char *utf8, canvas_color color) {
    size_t bytes = strlen(utf8);
    struct canvas_item *item;
    if (font >= CANVAS_FONTS || bytes >= TEXT_MOST || bytes > l->words_room - l->words_used) {
        l->dropped++;
        return;
    }
    item = next(l, CANVAS_ITEM_TEXT, (struct canvas_rect){x, y, pitch > 0 ? pitch : 0, 0}, color);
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
    if (item->rect.w > 0) {
        (void)canvas_text_pitched(c, fonts[item->value], item->rect.x, item->rect.y, item->px, item->rect.w, words,
                                  item->color);
        return;
    }
    (void)canvas_text(c, fonts[item->value], item->rect.x, item->rect.y, item->px, words, item->color);
}

/* One item on a canvas whose (0, 0) is the item's own. */
static void replay_item(const struct canvas_list *l, const struct canvas_item *item, struct canvas *c,
                        const struct canvas_font *const *fonts, uint32_t font_count) {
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

/* The item moved by (-dx, -dy): as it is drawn on the part of the canvas that begins there. */
static struct canvas_item moved(const struct canvas_item *item, int32_t dx, int32_t dy) {
    struct canvas_item m = *item;
    m.rect.x -= dx, m.rect.y -= dy;
    for (uint32_t k = 0; k < 6u; k += 2u) {
        m.points[k] -= (float)dx, m.points[k + 1u] -= (float)dy;
    }
    return m;
}

/* The canvas's pixels as they are, row after row with no gaps; NULL without memory. */
static uint32_t *copy_of(const struct canvas *c) {
    uint32_t *px = c->width > 0 && c->height > 0 ? malloc((size_t)c->width * (size_t)c->height * sizeof *px) : NULL;
    for (int32_t y = 0; px != NULL && y < c->height; y++) {
        memcpy(px + (size_t)y * (size_t)c->width, c->px + (int64_t)y * c->stride, (size_t)c->width * sizeof *px);
    }
    return px;
}

/* A pixels item's turn: what the canvas held in its rectangle before the replay, put back (cut to its clip). */
static void put_back(struct canvas *c, const uint32_t *before, const struct canvas_item *item) {
    struct canvas_rect r = canvas_clip(c, item->rect);
    if (item->clip.w > 0 && item->clip.h > 0) {
        struct canvas part = {NULL, item->clip.x + item->clip.w, item->clip.y + item->clip.h, 0};
        struct canvas_rect cut = canvas_clip(&part, r);
        int32_t x = cut.x > item->clip.x ? cut.x : item->clip.x, y = cut.y > item->clip.y ? cut.y : item->clip.y;
        r = (struct canvas_rect){x, y, cut.x + cut.w - x, cut.y + cut.h - y};
    }
    for (int32_t y = r.y; before != NULL && r.w > 0 && y < r.y + r.h; y++) {
        memcpy(c->px + (int64_t)y * c->stride + r.x, before + (size_t)y * (size_t)c->width + (size_t)r.x,
               (size_t)r.w * sizeof *before);
    }
}

void canvas_list_replay(const struct canvas_list *l, struct canvas *c, const struct canvas_font *const *fonts,
                        uint32_t font_count) {
    uint32_t *before = canvas_list_has_pixels(l) ? copy_of(c) : NULL;
    canvas_say_hush(1); /* a replay says nothing */
    for (uint32_t i = 0; i < l->count; i++) {
        const struct canvas_item *item = &l->items[i];
        struct canvas_rect in = canvas_clip(c, item->clip);
        if (item->kind == CANVAS_ITEM_PIXELS) {
            put_back(c, before, item);
        } else if (item->clip.w <= 0 || item->clip.h <= 0) {
            replay_item(l, item, c, fonts, font_count);
        } else if (in.w > 0 && in.h > 0) {
            struct canvas part = {c->px + (int64_t)in.y * c->stride + in.x, in.w, in.h, c->stride};
            struct canvas_item m = moved(item, in.x, in.y);
            replay_item(l, &m, &part, fonts, font_count);
        }
    }
    canvas_say_hush(-1);
    free(before);
}

/* The window whose drawing is said, and how deep in calls that draw with other calls. */
static struct {
    struct canvas_list *list;
    struct canvas window;
    int hushed;
    bool only; /* said and not drawn */
} saying;

void canvas_saying(struct canvas_list *l, const struct canvas *window) {
    saying.list = l;
    saying.window = l != NULL ? *window : (struct canvas){0};
    saying.only = l != NULL && saying.only;
}

void canvas_saying_only(bool only) {
    saying.only = only && saying.list != NULL;
}

void canvas_say_hush(int by) {
    saying.hushed += by;
}

/* The list that hears what is drawn on `c`, with where `c` lies in the window; NULL when none does. */
static struct canvas_list *said_of(const struct canvas *c, struct canvas_rect *lies) {
    const struct canvas *w = &saying.window;
    int64_t from;
    if (saying.list == NULL || saying.hushed != 0 || c->stride != w->stride || c->px < w->px ||
        c->px >= w->px + (int64_t)w->height * w->stride) {
        return NULL;
    }
    from = c->px - w->px;
    *lies = (struct canvas_rect){(int32_t)(from % w->stride), (int32_t)(from / w->stride), c->width, c->height};
    return saying.list;
}

/* The items added since `from`, placed where their canvas lies and cut to it. */
static void placed(struct canvas_list *l, uint32_t from, struct canvas_rect lies) {
    for (uint32_t i = from; i < l->count; i++) {
        struct canvas_item *item = &l->items[i];
        item->clip = lies;
        item->rect.x += lies.x, item->rect.y += lies.y;
        for (uint32_t k = 0; k < 6u; k += 2u) {
            item->points[k] += (float)lies.x, item->points[k + 1u] += (float)lies.y;
        }
    }
}

/* One drawing call said: `add` adds its item to the list that hears `c`, if one does. The call's
 * answer: whether it was said only. */
#define SAY(c, add)                                   \
    do {                                              \
        struct canvas_rect lies;                      \
        struct canvas_list *said = said_of(c, &lies); \
        if (said == NULL) {                           \
            return false;                             \
        }                                             \
        uint32_t from = said->count;                  \
        add;                                          \
        placed(said, from, lies);                     \
        return saying.only;                           \
    } while (0)

bool canvas_say_cannot(const struct canvas *c) {
    struct canvas_rect lies;
    struct canvas_list *said = said_of(c, &lies);
    if (said == NULL) {
        return false;
    }
    said->dropped++;
    return saying.only;
}

void canvas_say_pixels(const struct canvas *c, struct canvas_rect r) {
    struct canvas_rect lies;
    struct canvas_list *said = said_of(c, &lies);
    if (said != NULL) {
        uint32_t from = said->count;
        canvas_list_pixels(said, r);
        placed(said, from, lies);
    }
}

bool canvas_say_fill(const struct canvas *c, struct canvas_rect r, canvas_color color) {
    SAY(c, canvas_list_fill(said, r, color));
}

bool canvas_say_fill_over(const struct canvas *c, struct canvas_rect r, canvas_color color) {
    SAY(c, canvas_list_fill_over(said, r, color));
}

bool canvas_say_round_rect(const struct canvas *c, struct canvas_rect r, int32_t radius, canvas_color color) {
    SAY(c, canvas_list_round_rect(said, r, radius, color));
}

bool canvas_say_triangle(const struct canvas *c, const float xy[6], canvas_color color) {
    SAY(c, canvas_list_triangle(said, xy, color));
}

bool canvas_say_text(const struct canvas *c, const struct canvas_font *f, int32_t x, int32_t y, float px,
                     const char *utf8, canvas_color color) {
    SAY(c, canvas_list_text(said, f->number, x, y, px, utf8, color));
}

bool canvas_say_text_pitched(const struct canvas *c, const struct canvas_font *f, int32_t x, int32_t y, float px,
                             int32_t pitch, const char *utf8, canvas_color color) {
    SAY(c, canvas_list_text_pitched(said, f->number, x, y, px, pitch, utf8, color));
}
