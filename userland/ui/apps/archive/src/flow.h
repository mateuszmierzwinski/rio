/* flow: one piece of work from its start to its end, with no window: an
 * archive opened (listed), extracted, a single packed file unpacked, an
 * archive made. Each runs bsdtar or bsdcat as a child (runner.h) and is
 * moved on by flow_poll, which whoever owns the window calls between
 * events; so the window stays alive, shows flow_progress, and can cancel.
 *
 * An extraction goes: the names as the archive has them are read and
 * checked (names.h); the plan is made (plan.h: links pointing outside are
 * left out, a bad name refuses it all); an archive that unpacks to more
 * than there is room for, or to a thousand times its size, is asked about
 * (FLOW_ASKING, answered with flow_answer); then bsdtar extracts with -k,
 * so nothing that is there is written over. **Cancelling removes nothing
 * already written**, and the last words say so.
 *
 * When a flow has ended, `said` holds what to tell the person (nothing
 * for an archive that simply opened), `end` how it went. */
#ifndef RIO_ARCHIVE_FLOW_H
#define RIO_ARCHIVE_FLOW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "entries.h"
#include "kind.h"
#include "mtree.h"
#include "names.h"
#include "outname.h"
#include "plan.h"
#include "runner.h"
#include "tail.h"

#define FLOW_LINES 8u
#define FLOW_LINE 200u

/* An archive that was opened. */
struct archive {
    char path[OUT_PATH_MAX];
    enum archive_kind kind;
    bool listed;      /* its entries were read, or it is a single packed file */
    bool single;      /* a packed file with no tar inside: unpacked, not extracted */
    uint64_t packed;  /* its size on the disk */
    uint32_t refused; /* lines of the listing that could not be read */
    struct entries entries;
};

enum flow_stage {
    FLOW_IDLE = 0,
    FLOW_LISTING,
    FLOW_CHECKING,
    FLOW_ASKING,
    FLOW_EXTRACTING,
    FLOW_PACKING,
    FLOW_UNPACKING,
    FLOW_ENDED,
};

/* How a flow ended: the program's exit codes for it. */
enum flow_end { FLOW_WELL = 0, FLOW_FAILED = 1, FLOW_CANCELLED = 3 };

struct flow {
    const char *bsdtar, *bsdcat; /* the tools' paths */
    enum flow_stage stage;
    enum flow_end end;
    struct runner run;
    struct tail tail;
    struct mtree mtree;
    struct names names;
    struct archive *archive;
    char folder[OUT_PATH_MAX]; /* where to extract into, or where the new folder is made */
    char stem[OUT_NAME_MAX];   /* not empty: a new folder of this name (numbered when taken) is made in `folder` first */
    char **only;               /* the entries to extract, the flow's own memory; none: all */
    size_t onlys;
    struct plan plan;
    uint32_t kept;             /* files that were there already */
    char made[OUT_PATH_MAX];   /* the folder extracted into, or the file made */
    char said[FLOW_LINES][FLOW_LINE];
    uint32_t lines;
};

/* Before anything else. The tools' paths are kept, not copied. */
void flow_init(struct flow *f, const char *bsdtar, const char *bsdcat);

/* Frees what the flow holds; a tool still running is ended and waited for first. */
void flow_free(struct flow *f);

void archive_init(struct archive *a);
void archive_free(struct archive *a);

/* Opens the file at `path` into `a`: its kind is told by its first bytes,
 * and its listing is started. False, with the flow ended and the reason in
 * `said`, when it is no archive or nothing could be started. */
bool flow_open(struct flow *f, struct archive *a, const char *path);

/* Extracts from the opened archive into `folder`, or, with a `stem`, into
 * a new folder of that name made there. `only` (its `onlys` names, each
 * malloc'd, and the array too) becomes the flow's and is freed by it; NULL
 * and 0 for everything. A single packed file is unpacked into `folder`. */
bool flow_extract(struct flow *f, struct archive *a, const char *folder, const char *stem, char **only, size_t onlys);

/* Extracts the opened archive beside itself: straight into its folder when
 * all of it is in one thing at the top, else into a new folder named after
 * the archive without its suffixes. */
bool flow_extract_here(struct flow *f, struct archive *a);

/* Makes the archive `out` (its suffix says of what kind) of `names`, which are all in `folder`. */
bool flow_pack(struct flow *f, const char *out, const char *folder, const char *const *names, size_t count);

/* Moves the work on, waiting up to `timeout_ms` for the tool. True while a tool runs. */
bool flow_poll(struct flow *f, int timeout_ms);

/* Whether a tool runs now. */
bool flow_busy(const struct flow *f);

/* The answer to what FLOW_ASKING asked: go on, or leave it. */
void flow_answer(struct flow *f, bool go_on);

/* Ends what runs (SIGTERM) or answers a question with no. Nothing written is removed. */
void flow_cancel(struct flow *f);

/* One line saying what is being done and how far it is. "" when nothing runs. */
void flow_progress(const struct flow *f, char *out, size_t room);

#endif
