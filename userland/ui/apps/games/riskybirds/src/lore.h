/* lore: the story of Risky Birds, as the game tells it: the stages of the
 * crossing (each begins at a step of the flight, in step with the
 * difficulty), the one quiet line a stage shows as it begins, the scenes of
 * the opening, and what the card at a flight's end says of how far the flock
 * got.
 *
 * The story. Before the frost the marsh birds leave the Reedhome and cross
 * the Wide Water in one night. The old birds say the swells are the water
 * remembering every flock it kept, and they call the calm air above "the
 * haven": nothing reaches a bird there, and it carries nobody across, since
 * the water only draws along those who fly close to it. Whoever is still in
 * the flock at the Morning Shore is counted at first light.
 *
 * Pure: words and numbers, no drawing, no files, no clock. */
#ifndef RIO_GAMES_RISKYBIRDS_LORE_H
#define RIO_GAMES_RISKYBIRDS_LORE_H

#include <stddef.h>
#include <stdint.h>

enum lore_stage {
    LORE_HOME_MARSH = 0, /* dusk over the Reedhome */
    LORE_OPEN_WATER,     /* the blue hour, the first stars */
    LORE_STORM_FRONT,    /* rain, and light far inside the clouds */
    LORE_MOON_ROAD,      /* deep night, the moon's path on the water */
    LORE_MORNING_SHORE,  /* first light, and land */
    LORE_STAGES,
};

#define LORE_TURN 300u       /* steps a stage takes to become itself out of the one before: ten seconds */
#define LORE_SHARE_WHOLE 256 /* a share that is all of it */
#define LORE_LINE_FROM 24u   /* steps into a stage before its line begins to show */
#define LORE_LINE_RISE 36u   /* steps the line takes to come */
#define LORE_LINE_STAY 170u  /* steps it stays whole */
#define LORE_LINE_FALL 54u   /* steps it takes to go */
#define LORE_SCENES 3u       /* the opening's pictures */
#define LORE_SCENE_STEPS 240u /* steps one of them is shown: eight seconds */
#define LORE_SCENE_FADE 24u  /* of which this many coming, and as many going */
#define LORE_EPITAPH 64u     /* room for the words of a flight's end */

/* The step at which a stage begins; the last stage's for anything past it. */
uint32_t lore_stage_start(uint32_t stage);

/* The stage a flight is in after `ticks` steps: the last one for ever, once it began. */
uint32_t lore_stage_at(uint32_t ticks);

/* How much the stage at `ticks` is itself, from 0 (still the stage before)
 * to LORE_SHARE_WHOLE: it rises over the stage's first LORE_TURN steps. The
 * first stage is whole from the first step. */
int32_t lore_share_at(uint32_t ticks);

/* A stage's name and its one sentence; the last stage's for anything past it. */
const char *lore_stage_name(uint32_t stage);
const char *lore_stage_line(uint32_t stage);

/* How strongly a stage's line shows `since` steps after the stage began, 0
 * to 255: nothing at first, rising, staying, falling, and nothing after. */
uint8_t lore_line_alpha(uint32_t since);

/* Which scene of the opening is shown `clock` steps into it; LORE_SCENES when it is over. */
uint32_t lore_scene_at(uint32_t clock);

/* How strongly that scene shows, 0 to 255: it comes and goes over LORE_SCENE_FADE steps. 0 when the opening is over. */
uint8_t lore_scene_alpha(uint32_t clock);

/* A scene's two lines and the stage whose world it is drawn in; the last scene's for anything past it. */
const char *lore_scene_title(uint32_t scene);
const char *lore_scene_line(uint32_t scene);
uint32_t lore_scene_stage(uint32_t scene);

/* How far the flock got, in the story's words, for a flight that ended in
 * `stage` with `flock` birds (the leader counted): "Lost over open water
 * with five", "Reached the Morning Shore with eight", "... alone" for one.
 * Written to `words` of `room` bytes, cut to fit; the words' length. */
size_t lore_epitaph(uint32_t stage, uint32_t flock, char *words, size_t room);

#endif
