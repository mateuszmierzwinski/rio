/* defrag — a volume as a grid of blocks, and what a file's rewrite does to it
 * (plan K10.11; Matt, 2026-12-29: as Windows 98's defragmenter showed it,
 * blocks coloured by what they hold and seen to move).
 *
 * The volume is cut into DEFRAG_CELLS equal parts. The kernel says how full
 * each is (`/proc/diskmap`) and where a file's runs lie (`/proc/fileruns`);
 * a file being rewritten has the parts it is read from and the parts it is
 * written to marked for the picture.
 *
 * Pure: the texts are read and the files moved by defrag_run.c. */
#ifndef RIO_DISKS_DEFRAG_H
#define RIO_DISKS_DEFRAG_H

#include <stdbool.h>
#include <stdint.h>

#define DEFRAG_COLS 56u
#define DEFRAG_ROWS 12u
#define DEFRAG_CELLS (DEFRAG_COLS * DEFRAG_ROWS)
#define DEFRAG_RUNS 128u

enum defrag_mark { DEFRAG_PLAIN, DEFRAG_READING, DEFRAG_WRITING, DEFRAG_MOVED };

struct defrag_map {
    uint64_t blocks;             /* the volume's size */
    uint8_t level[DEFRAG_CELLS]; /* how full each part is, 0 to 9 */
    uint8_t mark[DEFRAG_CELLS];  /* enum defrag_mark: what is happening there */
};

struct defrag_runs {
    uint32_t count; /* the runs the file has */
    uint32_t kept;  /* how many of them are in `run` */
    struct {
        uint64_t first;
        uint32_t blocks;
    } run[DEFRAG_RUNS];
};

/* The kernel's map text ("blocks <n> cells <c>", then c digits) taken; the
 * marks are left as they are. False for anything else, or another count of
 * cells than DEFRAG_CELLS. */
bool defrag_map_take(struct defrag_map *m, const char *text);

/* The kernel's text about a file ("runs <n> blocks <b>", then "<first>
 * <blocks>" lines) taken. False for anything else ("error ..."). */
bool defrag_runs_take(struct defrag_runs *r, const char *text);

/* The parts the file's runs lie in given `mark`. */
void defrag_mark_runs(struct defrag_map *m, const struct defrag_runs *r, enum defrag_mark mark);

/* Every part marked `from` given `to` (the reading done: plain again; the
 * writing done: moved). */
void defrag_remark(struct defrag_map *m, enum defrag_mark from, enum defrag_mark to);

/* Whether a file in these runs is worth rewriting (it lies in pieces), and
 * whether the copy in `after` is the better one (fewer pieces). */
bool defrag_worth(const struct defrag_runs *r);
bool defrag_better(const struct defrag_runs *before, const struct defrag_runs *after);

#endif
