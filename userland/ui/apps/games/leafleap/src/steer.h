/* steer: what the player asks of a step of the climb, from the keys and
 * from the camera's moves (the motion kit), and what the game says about
 * the camera in words. The keys always work; the camera steers once the kit
 * knows where the player rests. Pure.
 *
 * Gentle to small children: a lean past the kit's dead zone runs Kip at a
 * third of full speed at the least, so a small lean is seen to do
 * something. */
#ifndef RIO_GAMES_LEAFLEAP_STEER_H
#define RIO_GAMES_LEAFLEAP_STEER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "leafleap.h"
#include "motion.h"
#include "motion_camera.h"

#define STEER_LIT_STEPS 9u       /* a jump that was read stays lit on the panel this long */
#define STEER_FROM_A_CROUCH 12u  /* Space this soon after Down is the biggest hop */
#define STEER_LEAN_LEAST 85      /* of LEAFLEAP_FULL: the least a lean the kit reports runs Kip at */
#define STEER_WORDS 128u         /* room for the words about the camera */

/* The keys as they are held; `jump` is set when Space (or Up) goes down and taken by the next step. */
struct steer_keys {
    bool left, right, down;
    bool jump;
};

/* What the game reads just now, for the signs beside the player's outline. */
struct steer_reading {
    bool left, right, jump, crouch;
};

struct steer {
    struct steer_keys keys;
    struct steer_reading reading;
    bool synced;          /* the kit's count of jumps has been looked at once */
    uint32_t jumps_seen;  /* the kit's count when last looked at */
    uint32_t since_down;  /* steps since Down was last held */
    uint32_t lit;         /* steps the jump stays lit */
};

/* What is asked of the next step: the keys when one is held, else the
 * kit's moves when they mean something (`moves` NULL: no camera). A jump the
 * kit counted since the last look is one jump, however many it counted. */
struct leafleap_input steer_step(struct steer *s, const struct motion_moves *moves);

/* What the game says about the camera, into `words` (STEER_WORDS bytes):
 * why there is none, with the keys that play; what the player is to do
 * while the kit gets to know the room and them; nothing once it steers. */
void steer_words(const struct motion_camera_view *view, char *words);

#endif
