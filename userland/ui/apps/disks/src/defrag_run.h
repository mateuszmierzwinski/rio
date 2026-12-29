/* defrag_run — a volume analysed and its files rewritten into fewer pieces
 * (plan K10.11), on a thread of its own while the window draws.
 *
 * The rewrite is a copy beside the file and a rename over it: the copy is
 * taken only when it lies in fewer runs, and only when the file did not
 * change meanwhile. A file with more than one name, one changed in the last
 * minute, and anything that is not a plain file is passed over. The file
 * gets a new inode number; a program that had it open keeps the old one,
 * which is why the volume the system runs from is not defragmented. */
#ifndef RIO_DISKS_DEFRAG_RUN_H
#define RIO_DISKS_DEFRAG_RUN_H

#include <pthread.h>

#include "defrag.h"

enum defrag_phase { DEFRAG_IDLE, DEFRAG_ANALYSING, DEFRAG_ANALYSED, DEFRAG_MOVING, DEFRAG_DONE, DEFRAG_FAILED };

#define DEFRAG_FILES 2048u /* files in pieces remembered, at most: the rest wait for another run */

struct defrag_job {
    pthread_mutex_t lock;     /* protects everything below but `stop` */
    pthread_t thread;
    bool threaded;            /* a thread was started and not joined yet */
    char mount[64];           /* where the volume is mounted */
    enum defrag_phase phase;
    struct defrag_map map;
    uint32_t files;           /* plain files looked at */
    uint32_t in_pieces;       /* of them, in more than one run */
    uint32_t done, improved;  /* rewrites tried, and taken */
    char now[96];             /* the file being moved */
    int failed;               /* the errno the analysis ended with (DEFRAG_FAILED) */
    volatile bool stop;       /* asked to end after the file in hand */
};

/* The volume mounted at `mount` analysed: the map read and its files in
 * pieces found. The job goes to DEFRAG_ANALYSED, or DEFRAG_FAILED. */
void defrag_analyse(struct defrag_job *j, const char *mount);

/* Its files in pieces rewritten, one after another, until all are done or
 * `stop` is set. The job goes to DEFRAG_DONE. Only after an analysis. */
void defrag_move(struct defrag_job *j);

/* The thread waited for when it has ended (phase ANALYSED, DONE or FAILED). */
void defrag_settle(struct defrag_job *j);

/* A copy of the job's numbers and map for the window to draw from. */
void defrag_look(struct defrag_job *j, struct defrag_job *out);

#endif
