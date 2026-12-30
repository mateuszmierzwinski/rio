#define _GNU_SOURCE
#include "take.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "geom.h"
#include "pick.h"
#include "screen.h"
#include "store.h"
#include "winlist.h"

/* The delay asked for, and then a moment for the tool's own window to be gone from the screen. */
static void wait_before(int32_t delay) {
    struct timespec left = {delay + SCREEN_SETTLE_MS / 1000, (long)(SCREEN_SETTLE_MS % 1000) * 1000000L};
    while (nanosleep(&left, &left) != 0 && errno == EINTR) {
        continue; /* a signal: the rest of the wait */
    }
}

/* What of the frozen screen is wanted: all of it, or what is marked on it.
 * The windows are asked for before the marking's own window opens. */
static enum pick_result choose(const struct shot_args *args, struct ui *ui, const struct canvas_font *font,
                               const struct canvas *frozen, struct canvas_rect *chosen) {
    static struct canvas_rect window[WINLIST_MAX];
    struct pick_job job = {.ui = ui, .frozen = frozen, .font = font, .window = window, .by_window = args->mode == SHOT_WINDOW};
    *chosen = (struct canvas_rect){0, 0, frozen->width, frozen->height};
    if (args->mode == SHOT_SCREEN) {
        return PICK_TAKEN;
    }
    if (ui == NULL) {
        return PICK_FAILED;
    }
    job.windows = screen_windows(SCREEN_STATUS, SCREEN_WINDOWS, frozen->width, frozen->height, window, WINLIST_MAX);
    return pick_run(&job, chosen);
}

/* The picture written as a new file named for now. */
static bool save(struct take *out) {
    time_t now = time(NULL);
    if (localtime_r(&now, &out->when) == NULL || store_folder(getenv("HOME"), out->folder, sizeof out->folder) != 0) {
        out->failed_at = "the pictures folder could not be made";
        return false;
    }
    if (store_new(out->folder, &out->when, &out->picture, out->path, sizeof out->path) != 0) {
        out->failed_at = "the picture could not be saved";
        return false;
    }
    return true;
}

/* The chosen part of the frozen screen cut out and saved. */
static enum take_result cut_and_save(const struct canvas *frozen, struct canvas_rect chosen, struct take *out) {
    if (!geom_cut(frozen, chosen, &out->picture)) {
        out->failed_at = "nothing was marked";
        return TAKE_FAILED;
    }
    if (!save(out)) {
        free(out->picture.px);
        out->picture.px = NULL;
        return TAKE_FAILED;
    }
    return TAKE_SAVED;
}

enum take_result take_picture(const struct shot_args *args, struct ui *ui, const struct canvas_font *font, struct take *out) {
    struct canvas frozen = {NULL, 0, 0, 0};
    struct canvas_rect chosen;
    enum pick_result picked;
    enum take_result result = TAKE_CANCELLED;
    memset(out, 0, sizeof *out);
    wait_before(args->delay);
    (void)screen_refresh(SCREEN_STATUS, SCREEN_WINDOWS);
    if (screen_read(SCREEN_DEVICE, &frozen) != 0) {
        out->failed_at = "the screen could not be read";
        return TAKE_FAILED;
    }
    picked = choose(args, ui, font, &frozen, &chosen);
    if (picked == PICK_FAILED) {
        out->failed_at = "the screen could not be shown for marking";
        result = TAKE_FAILED;
    } else if (picked == PICK_TAKEN) {
        result = cut_and_save(&frozen, chosen, out);
    }
    free(frozen.px);
    return result;
}
