/* soundeffect — see soundeffect.h. */
#include "soundeffect.h"

#include <string.h>

_Static_assert(EFFECT_PARAMS_MAX == STREAMS_EFFECT_PARAMS, "the area has a word for each parameter of an effect");

/* The area's word for an effect; 0 when it has none. */
static uint32_t word_of(const struct effect *e) {
    for (uint32_t word = 1; word <= STREAMS_EFFECTS; word++) {
        if (strcmp(streams_effect(word), e->key) == 0) {
            return word;
        }
    }
    return 0;
}

void soundeffect_now(const struct streams_area *a, struct effect_choice *out) {
    uint32_t word = atomic_load_explicit(&a->effect, memory_order_relaxed), words[STREAMS_EFFECT_PARAMS];
    effect_choice_defaults(out, effect_named(streams_effect(word)));
    if (atomic_load_explicit(&a->effect_params_for, memory_order_acquire) != word) {
        return;
    }
    for (uint32_t i = 0; i < STREAMS_EFFECT_PARAMS; i++) {
        words[i] = atomic_load_explicit(&a->effect_param[i], memory_order_relaxed);
    }
    (void)effect_choice_take_words(out, words);
}

void soundeffect_ask(struct streams_area *a, const struct effect_choice *c) {
    uint32_t word = word_of(c->effect);
    if (word == 0) {
        return;
    }
    atomic_store(&a->effect_params_for, word);
    for (uint32_t i = 0; i < c->effect->params; i++) {
        atomic_store(&a->effect_param[i], effect_param_word(c->value[i]));
    }
    atomic_fetch_add(&a->effect_params_serial, 1u);
    atomic_store(&a->effect, word);
}
