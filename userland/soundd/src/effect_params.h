/* effect_params — the 3D effects a person may choose and what can be set on
 * each (plan E3.10): the one table soundd and System Settings share.
 *
 * An effect is one of AudioLogic's algorithms under the key soundd's stage
 * names it by, with the name Settings shows and its parameters: the key the
 * stage's `set` takes, a label a person understands, a unit, and the range,
 * AudioLogic's own default (third_party/c/audiologic/core/config.h) and the
 * step a slider moves by. Only parameters the algorithm reads are here
 * (README.md says which were left out). "none" is first and has none.
 *
 * A choice is an effect with a value for each of its parameters. It travels
 * three ways, and every one of them is somebody else's text or memory:
 * words in the streams area (streams.h), lines in EFFECT_CONF, and `set`
 * calls on the stage. Everything read is checked here. Pure: no files, no
 * area, no sound. */
#ifndef SOUNDD_EFFECT_PARAMS_H
#define SOUNDD_EFFECT_PARAMS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EFFECT_PARAMS_MAX 8u
#define EFFECT_UNSET "none" /* what a system that was never set plays with (Matt, 2026-12-29): soundd's -a when none is given */
#define EFFECT_CONF "/etc/rio/sound-effect.conf" /* what Settings chose, kept: soundd reads it when it starts */
#define EFFECT_CONF_ROOM 512u                    /* more than the longest choice written out */
#define EFFECT_TEXT_ROOM 24u                     /* a value as text, with its unit */

struct effect_param {
    const char *key;   /* the stage's knob */
    const char *label; /* what Settings calls it */
    const char *unit;  /* "" for a plain number */
    float min, max, def, step;
};

struct effect {
    const char *key;  /* soundd's name for it: "none", or AudioLogic's algorithm */
    const char *name; /* what Settings shows */
    uint32_t params;
    struct effect_param param[EFFECT_PARAMS_MAX];
};

/* An effect and a value for each of its parameters, each inside its range. */
struct effect_choice {
    const struct effect *effect; /* never NULL once made by a function here */
    float value[EFFECT_PARAMS_MAX];
};

/* How many effects are offered, "none" among them. */
uint32_t effects_offered(void);

/* The effect at a place of the offered list (0 is "none"); NULL past its end. */
const struct effect *effect_at(uint32_t place);

/* The offered effect with that key; NULL for a key that names none (an
 * algorithm no longer offered, such as deep_field, is none of them). */
const struct effect *effect_named(const char *key);

/* The parameter's place in the effect (the index of its word in the streams
 * area and of its value in a choice); `e->params` when it has no such key. */
uint32_t effect_param_place(const struct effect *e, const char *key);

/* Whether `v` is a number inside the parameter's range (NaN is not). */
bool effect_param_takes(const struct effect_param *p, float v);

/* A slider's level (0..100) for a value and the value at a level: the range
 * end to end, the value on a whole step. Anything outside is brought in. */
int32_t effect_param_level(const struct effect_param *p, float v);
float effect_param_at_level(const struct effect_param *p, int32_t level);

/* A value as the word the streams area carries (its float's bits), and a
 * word somebody stored there read back: false, and *v left alone, for one
 * that is no number; one outside the range is brought to its nearer end. */
uint32_t effect_param_word(float v);
bool effect_param_from_word(const struct effect_param *p, uint32_t word, float *v);

/* A value as the stage's `set` takes it, and as a person reads it ("6 dB"). */
void effect_param_knob_text(float v, char out[EFFECT_TEXT_ROOM]);
void effect_param_shown_text(const struct effect_param *p, float v, char out[EFFECT_TEXT_ROOM]);

/* The effect at its defaults; NULL is "none". */
void effect_choice_defaults(struct effect_choice *c, const struct effect *e);

/* The choice's values taken from the area's words (EFFECT_PARAMS_MAX of
 * them, by place): a word that is no number leaves its value as it was.
 * True when a value changed. */
bool effect_choice_take_words(struct effect_choice *c, const uint32_t *words);

/* EFFECT_CONF's text read: `effect=<key>` first, then a `<param>=<number>`
 * line for any of its parameters (the others stay at their defaults); empty
 * lines and lines that begin with '#' are passed over. False for anything
 * else (no effect line, an unknown effect or parameter, a value that is no
 * number or outside its range, a line too long), and *out is then "none". */
bool effect_choice_parse(const char *text, struct effect_choice *out);

/* What the sound server starts with: the choice `kept_text` holds
 * (EFFECT_CONF's; NULL: there is no such file) when it is sound; otherwise
 * the effect `asked` for by name at its defaults, which is "none" for a
 * name that is not offered. */
void effect_choice_at_start(const char *kept_text, const char *asked, struct effect_choice *out);

/* The choice as EFFECT_CONF's text; how many characters, 0 without room. */
size_t effect_choice_format(const struct effect_choice *c, char *out, size_t room);

#ifdef __cplusplus
}
#endif

#endif
