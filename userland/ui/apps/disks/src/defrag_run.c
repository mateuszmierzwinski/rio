#define _GNU_SOURCE
#include "defrag_run.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define PATH_ROOM 512u
#define DEPTH 24             /* folders inside folders followed */
#define TEMP_NAME ".rio-defrag.tmp"
#define QUIET_SECONDS 60     /* a file changed more recently is left: somebody may be writing it */
#define SHOW_MS 140          /* how long a move's marks stay before the next file */
#define MAP_EVERY 6u         /* the map is read again after this many rewrites */

/* The files in pieces the analysis found, for the move. One job at a time. */
static char found[DEFRAG_FILES][PATH_ROOM];
static uint32_t founds;

/* Writes `ask` to the kernel's file at `path` and reads its answer back. */
static bool ask(const char *path, const char *text, char *answer, size_t room) {
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    ssize_t n = fd >= 0 ? write(fd, text, strlen(text)) : -1;
    if (fd >= 0) {
        close(fd);
    }
    fd = n > 0 ? open(path, O_RDONLY | O_CLOEXEC) : -1;
    n = fd >= 0 ? read(fd, answer, room - 1u) : -1;
    if (fd >= 0) {
        close(fd);
    }
    answer[n > 0 ? n : 0] = '\0';
    return n > 0;
}

static bool runs_of(const char *path, struct defrag_runs *r) {
    static __thread char answer[8192];
    return ask("/proc/fileruns", path, answer, sizeof answer) && defrag_runs_take(r, answer);
}

/* The volume's map read into the job (its marks kept). */
static bool read_the_map(struct defrag_job *j) {
    static __thread char answer[DEFRAG_CELLS + 128u], text[96];
    struct defrag_map fresh;
    snprintf(text, sizeof text, "%u %s", DEFRAG_CELLS, j->mount);
    if (!ask("/proc/diskmap", text, answer, sizeof answer)) {
        return false;
    }
    pthread_mutex_lock(&j->lock);
    fresh = j->map;
    if (defrag_map_take(&fresh, answer)) {
        j->map = fresh;
    }
    pthread_mutex_unlock(&j->lock);
    return fresh.blocks != 0;
}

/* ── the analysis ──────────────────────────────────────────────────────── */

/* A plain file with one name: counted, and remembered when it lies in pieces. */
static void look_at_a_file(struct defrag_job *j, const char *path, const struct stat *st) {
    struct defrag_runs r;
    bool pieces = st->st_nlink == 1 && st->st_size > 0 && runs_of(path, &r) && defrag_worth(&r);
    pthread_mutex_lock(&j->lock);
    j->files++;
    if (pieces) {
        j->in_pieces++;
        if (founds < DEFRAG_FILES) {
            snprintf(found[founds++], PATH_ROOM, "%s", path);
        }
        defrag_mark_runs(&j->map, &r, DEFRAG_READING); /* shown as it is found: the pieces light up */
    }
    pthread_mutex_unlock(&j->lock);
}

/* Everything under `dir` on the device `dev`: files looked at, folders gone into. */
static void walk(struct defrag_job *j, const char *dir, dev_t dev, int depth) {
    char path[PATH_ROOM];
    DIR *d = depth < DEPTH && !j->stop ? opendir(dir) : NULL;
    const struct dirent *e;
    struct stat st;
    while (d != NULL && !j->stop && (e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0 || strcmp(e->d_name, TEMP_NAME) == 0 ||
            snprintf(path, sizeof path, "%s/%s", strcmp(dir, "/") == 0 ? "" : dir, e->d_name) >= (int)sizeof path ||
            lstat(path, &st) != 0 || st.st_dev != dev) {
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            walk(j, path, dev, depth + 1);
        } else if (S_ISREG(st.st_mode)) {
            look_at_a_file(j, path, &st);
        }
    }
    if (d != NULL) {
        closedir(d);
    }
}

static void *analysis(void *arg) {
    struct defrag_job *j = arg;
    struct stat st;
    bool ok = stat(j->mount, &st) == 0 && read_the_map(j);
    int failed = ok ? 0 : (errno != 0 ? errno : EIO);
    if (ok) {
        walk(j, j->mount, st.st_dev, 0);
    }
    pthread_mutex_lock(&j->lock);
    j->failed = failed;
    j->phase = ok ? DEFRAG_ANALYSED : DEFRAG_FAILED;
    pthread_mutex_unlock(&j->lock);
    return NULL;
}

/* ── the move ──────────────────────────────────────────────────────────── */

/* The file's bytes written to a new file `to`, with its owner, mode and
 * times, and made sure of on the disk.
 *
 * **The copy first says how large it will be** (fallocate, keeping the
 * size: RIO's XFS takes it as a word to its allocator). Without it the
 * allocator takes the smallest free run that holds one write, so a copy
 * filled the holes the move before it had left: four of five test files
 * came out in as many pieces as they went in (2026-12-29, on the board). */
static bool copy_to(const char *from, const char *to, const struct stat *st) {
    static __thread char piece[1u << 20];
    int in = open(from, O_RDONLY | O_CLOEXEC), out = in >= 0 ? open(to, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600) : -1;
    ssize_t n = 0;
    bool ok = out >= 0;
    if (ok) {
        if (fallocate(out, FALLOC_FL_KEEP_SIZE, 0, st->st_size) != 0) { /* refused elsewhere: the copy is judged by its runs anyway */
            fprintf(stderr, "rio-disks: no size hint for %s: %s\n", to, strerror(errno));
        }
    }
    while (ok && (n = read(in, piece, sizeof piece)) > 0) {
        /* Each piece made sure of before the next: the file cache writes back what it holds newest first,
         * and a file whose end is written before its start has its start filled in block by block, wherever
         * a block is free (the copy's twelve runs lay in reverse, 2026-12-29). */
        ok = write(out, piece, (size_t)n) == n && fsync(out) == 0;
    }
    ok = ok && n == 0 && fchown(out, st->st_uid, st->st_gid) == 0 && fchmod(out, st->st_mode & 07777) == 0 &&
         futimens(out, (const struct timespec[2]){st->st_atim, st->st_mtim}) == 0 && fsync(out) == 0;
    if (out >= 0) {
        close(out);
    }
    if (in >= 0) {
        close(in);
    }
    return ok;
}

static void pause_ms(long ms) {
    const struct timespec t = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&t, NULL);
}

/* The marks of the move just shown settled: what was read is plain again,
 * what was written stays as moved when the copy was taken. */
static void settle_the_marks(struct defrag_job *j, bool taken) {
    pthread_mutex_lock(&j->lock);
    defrag_remark(&j->map, DEFRAG_READING, DEFRAG_PLAIN);
    defrag_remark(&j->map, DEFRAG_WRITING, taken ? DEFRAG_MOVED : DEFRAG_PLAIN);
    j->done++;
    j->improved += taken ? 1u : 0u;
    pthread_mutex_unlock(&j->lock);
}

/* Whether the file is still the one that was copied: its size and its time of change. */
static bool unchanged(const char *path, const struct stat *was) {
    struct stat now;
    return lstat(path, &now) == 0 && S_ISREG(now.st_mode) && now.st_nlink == 1 && now.st_size == was->st_size &&
           now.st_mtim.tv_sec == was->st_mtim.tv_sec && now.st_mtim.tv_nsec == was->st_mtim.tv_nsec;
}

/* One file rewritten: copied beside itself, and the copy renamed over it
 * when it lies in fewer runs and the file did not change meanwhile. */
static void move_one(struct defrag_job *j, const char *path) {
    char temp[PATH_ROOM];
    struct defrag_runs before, after = {0};
    struct stat st;
    const char *slash = strrchr(path, '/');
    bool taken = false;
    if (slash == NULL || snprintf(temp, sizeof temp, "%.*s/%s", (int)(slash - path), path, TEMP_NAME) >= (int)sizeof temp ||
        lstat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_nlink != 1 || time(NULL) - st.st_mtim.tv_sec < QUIET_SECONDS ||
        !runs_of(path, &before) || !defrag_worth(&before)) {
        settle_the_marks(j, false);
        return;
    }
    pthread_mutex_lock(&j->lock);
    snprintf(j->now, sizeof j->now, "%s", slash + 1);
    defrag_mark_runs(&j->map, &before, DEFRAG_READING);
    pthread_mutex_unlock(&j->lock);
    (void)unlink(temp); /* one a run that was cut short left */
    if (copy_to(path, temp, &st) && runs_of(temp, &after)) {
        pthread_mutex_lock(&j->lock);
        defrag_mark_runs(&j->map, &after, DEFRAG_WRITING);
        pthread_mutex_unlock(&j->lock);
        pause_ms(SHOW_MS);
        taken = defrag_better(&before, &after) && unchanged(path, &st) && rename(temp, path) == 0;
    }
    if (!taken) {
        (void)unlink(temp);
    }
    settle_the_marks(j, taken);
}

static void *moving(void *arg) {
    struct defrag_job *j = arg;
    for (uint32_t i = 0; i < founds && !j->stop; i++) {
        move_one(j, found[i]);
        if (i % MAP_EVERY == MAP_EVERY - 1u) {
            (void)read_the_map(j);
        }
    }
    sync();
    (void)read_the_map(j);
    pthread_mutex_lock(&j->lock);
    j->now[0] = '\0';
    j->phase = DEFRAG_DONE;
    pthread_mutex_unlock(&j->lock);
    return NULL;
}

/* ── the job ───────────────────────────────────────────────────────────── */

static void start(struct defrag_job *j, void *(*run)(void *), enum defrag_phase phase) {
    j->stop = false;
    j->phase = phase;
    j->threaded = pthread_create(&j->thread, NULL, run, j) == 0;
    if (!j->threaded) {
        j->phase = DEFRAG_FAILED;
        j->failed = EAGAIN;
    }
}

void defrag_analyse(struct defrag_job *j, const char *mount) {
    defrag_settle(j);
    pthread_mutex_lock(&j->lock);
    memset(&j->map, 0, sizeof j->map);
    j->files = j->in_pieces = j->done = j->improved = 0;
    j->now[0] = '\0';
    founds = 0;
    snprintf(j->mount, sizeof j->mount, "%s", mount);
    pthread_mutex_unlock(&j->lock);
    start(j, analysis, DEFRAG_ANALYSING);
}

void defrag_move(struct defrag_job *j) {
    defrag_settle(j);
    pthread_mutex_lock(&j->lock);
    defrag_remark(&j->map, DEFRAG_READING, DEFRAG_PLAIN); /* the analysis's lights: each file shows its own now */
    pthread_mutex_unlock(&j->lock);
    start(j, moving, DEFRAG_MOVING);
}

void defrag_settle(struct defrag_job *j) {
    if (j->threaded) {
        (void)pthread_join(j->thread, NULL);
        j->threaded = false;
    }
}

void defrag_look(struct defrag_job *j, struct defrag_job *out) {
    pthread_mutex_lock(&j->lock);
    out->phase = j->phase, out->map = j->map, out->files = j->files, out->in_pieces = j->in_pieces;
    out->done = j->done, out->improved = j->improved, out->failed = j->failed;
    memcpy(out->now, j->now, sizeof out->now);
    pthread_mutex_unlock(&j->lock);
}
