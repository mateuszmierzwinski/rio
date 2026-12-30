/* shotargs: rio-shot's command line, with no screen: what is to be taken,
 * after how long, and the same words built again for the program to start
 * itself with. Pure.
 *
 *   rio-shot
 *   rio-shot -take screen|region|window [-delay SECONDS] [-show] */
#ifndef RIO_SHOT_ARGS_H
#define RIO_SHOT_ARGS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SHOT_DELAY_MAX 60 /* seconds */
#define SHOT_ARGV 7       /* the words of the longest command, and the NULL after them */
#define SHOT_DELAY_TEXT 4 /* room for a delay as text */

enum shot_mode { SHOT_SCREEN = 0, SHOT_REGION = 1, SHOT_WINDOW = 2, SHOT_MODES = 3 };

struct shot_args {
    bool take;           /* a picture is taken before any window of the tool opens */
    enum shot_mode mode; /* of what */
    int32_t delay;       /* seconds waited first */
    bool show;           /* the tool's window opens afterwards, with the picture */
};

/* "screen", "region" or "window" as a mode. False, with *mode left alone, for any other word. */
bool shot_mode_parse(const char *word, enum shot_mode *mode);

/* The mode's word on the command line; "screen" for what is no mode. */
const char *shot_mode_word(enum shot_mode mode);

/* A delay of 0 to SHOT_DELAY_MAX whole seconds, written in one or two
 * digits and nothing else. False, with *seconds left alone, otherwise. */
bool shot_delay_parse(const char *word, int32_t *seconds);

/* The command line read. False for anything that is not one of the two
 * forms above: an unknown word, -take without its mode, a delay out of
 * range, or -delay and -show without -take. */
bool shot_args_parse(int argc, char *const argv[], struct shot_args *out);

/* The words that take a picture as `args` says and show it afterwards:
 * `self`, -take, the mode, -delay, the seconds (written into `delay_text`),
 * -show, NULL. False when the delay is out of range. */
bool shot_command(const struct shot_args *args, const char *self, char delay_text[SHOT_DELAY_TEXT],
                  const char *argv[SHOT_ARGV]);

#endif
