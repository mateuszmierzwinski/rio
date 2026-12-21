#include "kernel/labels.h"

#include <stdbool.h>
#include <stddef.h>

#include "core/errno.h"
#include "core/proclabels.h"
#include "core/vma.h"
#include "kernel/fbdev.h"
#include "kernel/kmsdev.h"
#include "kernel/file.h"
#include "kernel/socket.h"
#include "kernel/uspace.h"

#define PROT_WRITE_BIT 2u

/* A display open: for writing unless the descriptor is read-only. */
static void note_a_descriptor(struct file *f, struct proclabel_facts *facts) {
    const struct sock *s;
    if (fbdev_owns(f) || kmsdev_owns(f)) {
        facts->display_read = true;
        facts->display_written = facts->display_written || (f->flags & O_ACCMODE) != O_RDONLY;
        return;
    }
    s = socket_of(f);
    facts->listening = facts->listening || (s != NULL && s->listening);
}

/* A display mapped: a shared mapping that may write writes the screen; a
 * private or read-only one only sees it. */
static void note_a_mapping(const struct vma *v, struct proclabel_facts *facts) {
    if (!fbdev_owns(v->file)) {
        return;
    }
    facts->display_read = true;
    facts->display_written =
        facts->display_written || ((v->flags & VMA_SHARED) != 0u && (v->prot & PROT_WRITE_BIT) != 0u);
}

uint32_t labels_of(const struct uproc *p) {
    struct proclabel_facts facts = {0};
    if (p == NULL) {
        return 0;
    }
    for (uint32_t i = 0; i < FD_MAX; i++) {
        if (p->fds[i] != NULL) {
            note_a_descriptor(p->fds[i], &facts);
        }
    }
    for (uint32_t i = 0; i < p->vmas.n; i++) {
        note_a_mapping(&p->vmas.v[i], &facts);
    }
    facts.desktop = p->desktop;
    return proclabels_of(&facts);
}

int32_t labels_mark_self(const char *text, uint32_t n) {
    struct uproc *me = uspace_current();
    bool desktop = false;
    if (me == NULL || !proclabels_parse_mark(text, n, &desktop)) {
        return KERR_INVAL;
    }
    me->desktop = desktop;
    return (int32_t)n;
}
