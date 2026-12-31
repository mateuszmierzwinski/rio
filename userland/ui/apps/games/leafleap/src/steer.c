#include "steer.h"

#include <stdio.h>

#define KEYS "The arrow keys run, Space jumps."

/* The run the kit's lean asks for: none inside its dead zone, then from STEER_LEAN_LEAST up to full. */
static int32_t run_for(float lean) {
    int32_t part = (int32_t)(lean * (float)LEAFLEAP_FULL);
    int32_t size = part < 0 ? -part : part;
    int32_t run = STEER_LEAN_LEAST + size * (LEAFLEAP_FULL - STEER_LEAN_LEAST) / LEAFLEAP_FULL;
    if (size == 0) {
        return 0;
    }
    run = run > LEAFLEAP_FULL ? LEAFLEAP_FULL : run;
    return part < 0 ? -run : run;
}

/* The jumps the kit counted since the last look, as one jump; the first look only notes the count. */
static bool camera_jumped(struct steer *s, const struct motion_moves *moves) {
    bool jumped = s->synced && moves->jumps != s->jumps_seen;
    s->synced = true;
    s->jumps_seen = moves->jumps;
    return jumped && moves->ready;
}

/* The keys' part of a step: a held arrow is a full lean, Space a jump, the biggest one soon after Down. */
static void read_the_keys(struct steer *s, struct leafleap_input *in) {
    s->since_down = s->keys.down ? 0 : (s->since_down < UINT32_MAX ? s->since_down + 1u : s->since_down);
    if (s->keys.left != s->keys.right) {
        in->lean = s->keys.left ? -LEAFLEAP_FULL : LEAFLEAP_FULL;
    }
    if (s->keys.jump) {
        in->jump = true;
        in->spring = s->since_down <= STEER_FROM_A_CROUCH ? LEAFLEAP_FULL : 0;
    }
    in->crouch = s->keys.down;
    s->keys.jump = false;
}

/* The camera's part: its lean where no arrow is held, its jump where Space gave none, its crouch. */
static void read_the_camera(struct steer *s, const struct motion_moves *moves, struct leafleap_input *in) {
    bool jumped = camera_jumped(s, moves);
    if (!moves->ready) {
        return;
    }
    if (s->keys.left == s->keys.right) {
        in->lean = run_for(moves->lean);
    }
    if (jumped && !in->jump) {
        in->jump = true;
        in->spring = (int32_t)(moves->spring * (float)LEAFLEAP_FULL);
    }
    in->crouch = in->crouch || moves->crouch;
}

struct leafleap_input steer_step(struct steer *s, const struct motion_moves *moves) {
    struct leafleap_input in = {0};
    read_the_keys(s, &in);
    if (moves != NULL) {
        read_the_camera(s, moves, &in);
    } else {
        s->synced = false;
    }
    s->lit = in.jump ? STEER_LIT_STEPS : (s->lit != 0 ? s->lit - 1u : 0);
    s->reading = (struct steer_reading){.left = in.lean < 0, .right = in.lean > 0, .jump = s->lit != 0, .crouch = in.crouch};
    return in;
}

/* What the player is to do while the camera is on and the kit does not steer yet; nothing once it does. */
static const char *what_to_do(const struct motion_moves *moves) {
    if (!moves->room_known) {
        return "Step out of the picture for a moment: Kip is looking at the room.";
    }
    if (!moves->present) {
        return "Stand where you can see yourself, or play with the keys.";
    }
    return moves->ready ? "" : "There you are! Stand still for a moment.";
}

void steer_words(const struct motion_camera_view *view, char *words) {
    if (view->state == MOTION_CAMERA_ON) {
        snprintf(words, STEER_WORDS, "%s", what_to_do(&view->moves));
    } else if (view->state == MOTION_CAMERA_OFF) {
        snprintf(words, STEER_WORDS, "%s", KEYS);
    } else {
        snprintf(words, STEER_WORDS, "%s %s", motion_camera_words(view->state), KEYS);
    }
}
