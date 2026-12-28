#include "core/waitmark.h"

#include <stddef.h>

void waitmark_begin(struct waitmark *w, const void *chan) {
    w->chan = chan;
    w->expecting = true;
    w->woken = false;
}

bool waitmark_must_block(struct waitmark *w) {
    bool came = w->expecting && w->woken;
    w->expecting = false;
    if (came) {
        w->chan = NULL;
    }
    return !came;
}

void waitmark_cancel(struct waitmark *w) {
    w->expecting = false;
    w->chan = NULL;
}

bool waitmark_wake(struct waitmark *w, const void *chan, bool asleep) {
    if (chan == NULL || w->chan != chan) {
        return false;
    }
    if (w->expecting) {
        w->woken = true; /* seen at its sleep, which then does not happen */
        return false;
    }
    if (!asleep) {
        return false;
    }
    w->woken = true;
    w->chan = NULL;
    return true;
}
