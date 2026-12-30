/* soundeffect — the sound server's 3D effect and its parameters, seen and
 * asked for from outside it (plan E3.10): words in the streams area
 * (soundd's streams.h) read against the table soundd and Settings share
 * (soundd's effect_params.h).
 *
 * The area is every playing program's: an effect word or a parameter word
 * is whatever somebody stored. All of it is read once and checked. */
#ifndef RIO_SETTINGS_SOUNDEFFECT_H
#define RIO_SETTINGS_SOUNDEFFECT_H

#include "effect_params.h"
#include "streams.h"

/* What the server plays with now: the effect its word names and the values
 * said for it. "None" for a word that names nothing offered; a value that
 * was not said for this effect, or is no number, is the default. */
void soundeffect_now(const struct streams_area *a, struct effect_choice *out);

/* The choice asked for: soundd takes it up within a few periods, and says
 * back what it plays. Nothing for an effect the area has no word for. */
void soundeffect_ask(struct streams_area *a, const struct effect_choice *c);

#endif
