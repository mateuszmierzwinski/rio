/* adjust — see adjust.h. */
#include "adjust.h"

#include <math.h>
#include <stddef.h>

/* A colour as hue (0..1 round the circle), saturation and lightness (0..1). */
struct hsl {
    float h, s, l;
};

static const struct adjust_setting brightness_settings[] = {{"Brightness", -100, 100, 0}, {"Contrast", -100, 100, 0}};
static const struct adjust_setting hue_settings[] = {{"Hue", -180, 180, 0}, {"Saturation", -100, 100, 0}, {"Lightness", -100, 100, 0}};
static const struct adjust_setting level_settings[] = {{"Black point", 0, 254, 0}, {"White point", 1, 255, 255}, {"Gamma x 100", 10, 500, 100}};

static int32_t kept(int32_t value, int32_t from, int32_t to) {
    return value < from ? from : value > to ? to : value;
}

static uint8_t brightened(uint32_t value, const int32_t *setting) {
    int32_t lit = (int32_t)value + setting[0] * 255 / 100;
    int32_t over = setting[1] >= 0 ? 100 : 100 + setting[1], under = setting[1] >= 0 ? 100 - setting[1] : 100;
    int32_t spread = under == 0 ? (lit >= 128 ? 255 : 0) : (lit - 128) * over / under + 128;
    return (uint8_t)kept(spread, 0, 255);
}

static uint8_t inverted(uint32_t value, const int32_t *setting) {
    (void)setting;
    return (uint8_t)(255u - value);
}

static uint8_t levelled(uint32_t value, const int32_t *setting) {
    int32_t black = setting[0], white = setting[1] > setting[0] ? setting[1] : setting[0] + 1;
    double share = ((double)value - black) / (white - black);
    share = share < 0 ? 0 : share > 1 ? 1 : share;
    return (uint8_t)lround(255.0 * pow(share, 100.0 / setting[2]));
}

/* What is known of each kind: its name, its settings, and what fills its channel table (NULL: none). */
static const struct {
    const char *name;
    const struct adjust_setting *setting;
    uint32_t settings;
    uint8_t (*channel)(uint32_t value, const int32_t *setting);
} kinds[ADJUSTS] = {
    [ADJUST_BRIGHTNESS_CONTRAST] = {"Brightness and contrast", brightness_settings, 2, brightened},
    [ADJUST_HUE_SATURATION] = {"Hue and saturation", hue_settings, 3, NULL},
    [ADJUST_INVERT] = {"Invert", NULL, 0, inverted},
    [ADJUST_DESATURATE] = {"Desaturate", NULL, 0, NULL},
    [ADJUST_LEVELS] = {"Levels", level_settings, 3, levelled},
};

/* A kind's setting `i` as it is taken: between its ends. */
static int32_t taken(const struct adjust *a, uint32_t i) {
    const struct adjust_setting *setting = &kinds[a->kind].setting[i];
    return kept(a->value[i], setting->least, setting->most);
}

const char *adjust_name(uint32_t kind) {
    return kind < ADJUSTS ? kinds[kind].name : "";
}

const struct adjust_setting *adjust_settings(uint32_t kind, uint32_t *count) {
    *count = kind < ADJUSTS ? kinds[kind].settings : 0;
    return kind < ADJUSTS ? kinds[kind].setting : NULL;
}

struct adjust_plan adjust_plan_of(const struct adjust *a) {
    struct adjust_plan plan = {.kind = a->kind < ADJUSTS ? a->kind : ADJUSTS, .nothing = a->kind >= ADJUSTS};
    int32_t setting[ADJUST_VALUES] = {0, 0, 0};
    bool at_start = plan.kind < ADJUSTS && kinds[plan.kind].settings != 0;
    for (uint32_t i = 0; plan.kind < ADJUSTS && i < kinds[plan.kind].settings; i++) {
        setting[i] = taken(a, i);
        at_start = at_start && setting[i] == kinds[plan.kind].setting[i].start;
    }
    plan.nothing = plan.nothing || at_start;
    for (uint32_t v = 0; v < 256u; v++) {
        plan.table[v] = plan.kind < ADJUSTS && kinds[plan.kind].channel != NULL ? kinds[plan.kind].channel(v, setting) : (uint8_t)v;
    }
    plan.turn = (float)setting[0] / 360.0f, plan.saturation = (float)setting[1] / 100.0f;
    plan.lightness = (float)setting[2] / 100.0f;
    return plan;
}

static float largest(float a, float b, float c) {
    return a > b ? (a > c ? a : c) : (b > c ? b : c);
}

static float smallest(float a, float b, float c) {
    return a < b ? (a < c ? a : c) : (b < c ? b : c);
}

static struct hsl hsl_of(float r, float g, float b) {
    float high = largest(r, g, b), low = smallest(r, g, b), span = high - low;
    struct hsl c = {0, 0, (high + low) / 2.0f};
    if (span <= 0) {
        return c;
    }
    c.s = span / (1.0f - fabsf(2.0f * c.l - 1.0f));
    if (high == r) {
        c.h = fmodf((g - b) / span + 6.0f, 6.0f) / 6.0f;
    } else {
        c.h = high == g ? ((b - r) / span + 2.0f) / 6.0f : ((r - g) / span + 4.0f) / 6.0f;
    }
    return c;
}

/* One channel of a colour from its hue: `shift` is 0 for red, 8 for green, 4 for blue. */
static float channel_of(struct hsl c, float shift) {
    float k = fmodf(shift + c.h * 12.0f, 12.0f), a = c.s * (c.l < 0.5f ? c.l : 1.0f - c.l);
    float least = smallest(k - 3.0f, 9.0f - k, 1.0f);
    return c.l - a * (least < -1.0f ? -1.0f : least);
}

static uint32_t as_byte(float share) {
    return (uint32_t)kept((int32_t)lroundf(share * 255.0f), 0, 255);
}

/* The hue turned, the saturation and the lightness scaled toward their ends. */
static uint32_t hue_shifted(const struct adjust_plan *plan, uint32_t pixel) {
    struct hsl c = hsl_of((float)((pixel >> 16) & 0xffu) / 255.0f, (float)((pixel >> 8) & 0xffu) / 255.0f, (float)(pixel & 0xffu) / 255.0f);
    c.h = fmodf(c.h + plan->turn + 1.0f, 1.0f);
    c.s = plan->saturation < 0 ? c.s * (1.0f + plan->saturation) : c.s + (1.0f - c.s) * plan->saturation;
    c.l = plan->lightness < 0 ? c.l * (1.0f + plan->lightness) : c.l + (1.0f - c.l) * plan->lightness;
    return (pixel & 0xff000000u) | as_byte(channel_of(c, 0.0f)) << 16 | as_byte(channel_of(c, 8.0f)) << 8 | as_byte(channel_of(c, 4.0f));
}

/* The colour's lightness as the eye weighs it (77, 150 and 29 of 256) in all three channels. */
static uint32_t greyed(uint32_t pixel) {
    uint32_t grey = (((pixel >> 16) & 0xffu) * 77u + ((pixel >> 8) & 0xffu) * 150u + (pixel & 0xffu) * 29u + 128u) >> 8;
    return (pixel & 0xff000000u) | grey << 16 | grey << 8 | grey;
}

uint32_t adjust_pixel(const struct adjust_plan *plan, uint32_t pixel) {
    if (plan->nothing) {
        return pixel;
    }
    if (plan->kind == ADJUST_HUE_SATURATION) {
        return hue_shifted(plan, pixel);
    }
    if (plan->kind == ADJUST_DESATURATE) {
        return greyed(pixel);
    }
    return (pixel & 0xff000000u) | (uint32_t)plan->table[(pixel >> 16) & 0xffu] << 16 |
           (uint32_t)plan->table[(pixel >> 8) & 0xffu] << 8 | plan->table[pixel & 0xffu];
}

void adjust_apply(uint32_t *px, const uint32_t *before, int32_t width, const struct selection *selection,
                  struct canvas_rect r, const struct adjust *a) {
    struct adjust_plan plan = adjust_plan_of(a);
    for (int32_t y = r.y; y < r.y + r.h; y++) {
        for (int32_t x = r.x; x < r.x + r.w; x++) {
            size_t i = (size_t)y * (size_t)width + (size_t)x;
            px[i] = select_covers(selection, x, y) ? adjust_pixel(&plan, before[i]) : before[i];
        }
    }
}
