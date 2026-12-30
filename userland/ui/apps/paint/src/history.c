#include "history.h"

#include <stdlib.h>
#include <string.h>

uint32_t history_room(int32_t width, int32_t height) {
    uint64_t bytes = (uint64_t)(width > 0 ? width : 0) * (uint64_t)(height > 0 ? height : 0) * sizeof(uint32_t);
    uint64_t fit = bytes != 0 ? HISTORY_BYTES / bytes : 0;
    return fit < 2u ? 2u : fit > HISTORY_STATES ? HISTORY_STATES : (uint32_t)fit;
}

static bool is_its_size(const struct history *h, const struct canvas *picture) {
    return h->count != 0 && picture->px != NULL && picture->width == h->width && picture->height == h->height;
}

static size_t row_bytes(const struct history *h) {
    return (size_t)h->width * sizeof(uint32_t);
}

/* The picture's rows copied into a state, which has no gap between rows. */
static void keep(const struct history *h, uint32_t *state, const struct canvas *picture) {
    for (int32_t y = 0; y < h->height; y++) {
        memcpy(state + (size_t)y * (size_t)h->width, picture->px + (size_t)y * (size_t)picture->stride, row_bytes(h));
    }
}

/* A state's rows copied into the picture. */
static void show(const struct history *h, const uint32_t *state, struct canvas *picture) {
    for (int32_t y = 0; y < h->height; y++) {
        memcpy(picture->px + (size_t)y * (size_t)picture->stride, state + (size_t)y * (size_t)h->width, row_bytes(h));
    }
}

/* The states after the one shown freed: a change made after stepping back leaves nothing to step forward to. */
static void forget_what_was_undone(struct history *h) {
    while (h->count > h->at + 1u) {
        free(h->state[--h->count]);
        h->state[h->count] = NULL;
    }
}

/* The oldest state taken out of the history; its memory is the caller's. */
static uint32_t *let_go_of_the_oldest(struct history *h) {
    uint32_t *oldest = h->state[0];
    memmove(&h->state[0], &h->state[1], (h->count - 1u) * sizeof h->state[0]);
    h->state[--h->count] = NULL;
    return oldest;
}

/* Memory for one more state: new while there is room, else the oldest's; the oldest's too when no new memory is to be had. */
static uint32_t *room_for_a_state(struct history *h) {
    uint32_t *state = h->count < h->room ? malloc((size_t)h->height * row_bytes(h)) : NULL;
    return state == NULL && h->count > 1u ? let_go_of_the_oldest(h) : state;
}

void history_end(struct history *h) {
    for (uint32_t i = 0; i < HISTORY_STATES; i++) {
        free(h->state[i]);
    }
    *h = (struct history){0};
}

bool history_begin(struct history *h, const struct canvas *picture) {
    history_end(h);
    if (picture->px == NULL || picture->width <= 0 || picture->height <= 0) {
        return false;
    }
    h->width = picture->width, h->height = picture->height;
    h->room = history_room(picture->width, picture->height);
    h->state[0] = malloc((size_t)h->height * row_bytes(h));
    if (h->state[0] == NULL) {
        *h = (struct history){0};
        return false;
    }
    keep(h, h->state[0], picture);
    h->count = 1;
    return true;
}

bool history_commit(struct history *h, const struct canvas *picture) {
    uint32_t *state;
    if (!is_its_size(h, picture)) {
        return false;
    }
    forget_what_was_undone(h);
    state = room_for_a_state(h);
    if (state == NULL) {
        return false;
    }
    keep(h, state, picture);
    h->state[h->count++] = state;
    h->at = h->count - 1u;
    return true;
}

bool history_can_undo(const struct history *h) {
    return h->count != 0 && h->at > 0;
}

bool history_can_redo(const struct history *h) {
    return h->at + 1u < h->count;
}

bool history_restore(const struct history *h, struct canvas *picture) {
    if (!is_its_size(h, picture)) {
        return false;
    }
    show(h, h->state[h->at], picture);
    return true;
}

bool history_undo(struct history *h, struct canvas *picture) {
    if (!history_can_undo(h) || !is_its_size(h, picture)) {
        return false;
    }
    h->at--;
    return history_restore(h, picture);
}

bool history_redo(struct history *h, struct canvas *picture) {
    if (!history_can_redo(h) || !is_its_size(h, picture)) {
        return false;
    }
    h->at++;
    return history_restore(h, picture);
}
