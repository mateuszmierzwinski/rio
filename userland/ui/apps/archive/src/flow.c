#define _GNU_SOURCE
#include "flow.h"

#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

#include "command.h"
#include "fmt.h"
#include "place.h"
#include "safe.h"

#define STOP_STEPS 40 /* x 50 ms: how long a tool told to end is waited for before it is killed */

void archive_init(struct archive *a) {
    memset(a, 0, sizeof *a);
    entries_init(&a->entries);
}

void archive_free(struct archive *a) {
    entries_free(&a->entries);
    archive_init(a);
}

void flow_init(struct flow *f, const char *bsdtar, const char *bsdcat) {
    memset(f, 0, sizeof *f);
    f->bsdtar = bsdtar, f->bsdcat = bsdcat;
    f->run.out_fd = f->run.err_fd = -1;
}

bool flow_busy(const struct flow *f) {
    return f->stage == FLOW_LISTING || f->stage == FLOW_CHECKING || f->stage == FLOW_EXTRACTING || f->stage == FLOW_PACKING ||
           f->stage == FLOW_UNPACKING;
}

static void forget_the_names(struct flow *f) {
    for (size_t i = 0; i < f->onlys; i++) {
        free(f->only[i]);
    }
    free(f->only);
    f->only = NULL, f->onlys = 0;
}

/* A tool still running is told to end, waited for a while, then killed: no child is left behind. */
static void stop_the_tool(struct flow *f) {
    runner_cancel(&f->run);
    for (int i = 0; i < STOP_STEPS && runner_step(&f->run, 50, NULL); i++) {
    }
    if (f->run.running) {
        (void)kill(f->run.pid, SIGKILL);
        (void)waitpid(f->run.pid, &f->run.status, 0);
        f->run.running = false;
    }
}

void flow_free(struct flow *f) {
    if (flow_busy(f)) {
        stop_the_tool(f);
    }
    forget_the_names(f);
    f->stage = FLOW_IDLE;
}

/* One more line of what is told to the person. */
__attribute__((format(printf, 2, 3))) static void say(struct flow *f, const char *format, ...) {
    va_list words;
    if (f->lines >= FLOW_LINES) {
        return;
    }
    va_start(words, format);
    (void)vsnprintf(f->said[f->lines++], FLOW_LINE, format, words);
    va_end(words);
}

/* The last lines the tool wrote on its standard error, told as they are. */
static void say_the_tail(struct flow *f) {
    for (uint32_t i = 0; i < TAIL_LINES && tail_line(&f->tail, i)[0] != '\0'; i++) {
        say(f, "%s", tail_line(&f->tail, i));
    }
}

static void end(struct flow *f, enum flow_end how) {
    f->stage = FLOW_ENDED, f->end = how;
    forget_the_names(f);
}

/* A new piece of work: nothing said yet. */
static void begin(struct flow *f, struct archive *a) {
    f->archive = a, f->lines = 0, f->end = FLOW_WELL, f->kept = 0;
    f->made[0] = '\0';
}

/* The built command started as the stage's tool. The command is freed
 * here; one that could not be built or started ends the flow as failed. */
static bool start(struct flow *f, struct command *c, enum flow_stage stage, int out_file) {
    static const char marks[] = {[FLOW_EXTRACTING] = 'x', [FLOW_PACKING] = 'a', [FLOW_ENDED] = 0};
    bool built = !c->failed && c->words != 0;
    int started = built ? runner_start(&f->run, c->word, out_file) : -1;
    tail_init(&f->tail, marks[stage]);
    if (!built) {
        say(f, "There are too many names to hand to the tool at once: choose fewer, or everything.");
    } else if (started != 0) {
        say(f, "The tool could not be started (%s):", strerror(errno));
        say(f, "    %s", c->word[0]);
    }
    command_free(c);
    if (started != 0) {
        end(f, FLOW_FAILED);
        return false;
    }
    f->stage = stage;
    return true;
}

bool flow_open(struct flow *f, struct archive *a, const char *path) {
    uint8_t head[KIND_HEAD];
    size_t have = 0;
    struct command c;
    begin(f, a);
    archive_free(a);
    snprintf(a->path, sizeof a->path, "%s", path);
    if (!place_head(path, head, sizeof head, &have, &a->packed)) {
        say(f, "This file cannot be read:");
        say(f, "    %s", path);
        end(f, FLOW_FAILED);
        return false;
    }
    a->kind = kind_of_bytes(head, have);
    if (a->kind == KIND_UNKNOWN) {
        say(f, "This is not an archive of a kind known here:");
        say(f, "    %s", path);
        say(f, "(A file is told by its first bytes, not by its name.)");
        end(f, FLOW_FAILED);
        return false;
    }
    mtree_init(&f->mtree);
    (void)command_list(&c, f->bsdtar, path);
    return start(f, &c, FLOW_LISTING, -1);
}

/* A single packed file unpacked by bsdcat into a new file in the folder. */
static bool start_unpacking(struct flow *f) {
    char folder[OUT_PATH_MAX], name[OUT_NAME_MAX], unpacked[OUT_NAME_MAX];
    struct command c;
    int fd = -1;
    if (out_split(f->archive->path, folder, sizeof folder, name, sizeof name) && out_unpacked(name, unpacked, sizeof unpacked)) {
        fd = place_new_file(f->folder, unpacked, f->made, sizeof f->made);
    }
    if (fd < 0) {
        say(f, "No new file could be made in");
        say(f, "    %s", f->folder);
        end(f, FLOW_FAILED);
        return false;
    }
    (void)command_unpack(&c, f->bsdcat, f->archive->path);
    return start(f, &c, FLOW_UNPACKING, fd);
}

bool flow_extract(struct flow *f, struct archive *a, const char *folder, const char *stem, char **only, size_t onlys) {
    struct command c;
    begin(f, a);
    forget_the_names(f);
    f->only = only, f->onlys = onlys;
    snprintf(f->folder, sizeof f->folder, "%s", folder);
    snprintf(f->stem, sizeof f->stem, "%s", stem != NULL && !a->single ? stem : "");
    if (!a->listed) {
        say(f, "No archive is open.");
        end(f, FLOW_FAILED);
        return false;
    }
    if (a->single) {
        return start_unpacking(f);
    }
    names_init(&f->names);
    (void)command_names(&c, f->bsdtar, a->path);
    return start(f, &c, FLOW_CHECKING, -1);
}

bool flow_extract_here(struct flow *f, struct archive *a) {
    char folder[OUT_PATH_MAX], name[OUT_NAME_MAX], stem[OUT_NAME_MAX];
    bool parted = out_split(a->path, folder, sizeof folder, name, sizeof name) && out_stem(name, stem, sizeof stem);
    if (!parted) {
        begin(f, a);
        say(f, "This archive has no folder to extract beside.");
        end(f, FLOW_FAILED);
        return false;
    }
    return flow_extract(f, a, folder, plan_one_at_the_top(&a->entries) ? NULL : stem, NULL, 0);
}

bool flow_pack(struct flow *f, const char *out, const char *folder, const char *const *names, size_t count) {
    struct command c;
    begin(f, NULL);
    snprintf(f->made, sizeof f->made, "%s", out);
    (void)command_create(&c, f->bsdtar, out, folder, names, count);
    return start(f, &c, FLOW_PACKING, -1);
}

/* ── when a tool has ended ─────────────────────────────────────────────── */

/* The listing ended. A packed file bsdtar finds no archive in is a single packed file. */
static void listed(struct flow *f) {
    struct archive *a = f->archive;
    mtree_end(&f->mtree, &a->entries);
    a->refused = f->mtree.refused;
    if (f->run.cancelled) {
        say(f, "Cancelled.");
        end(f, FLOW_CANCELLED);
    } else if (runner_code(&f->run) == 0 && f->mtree.state == MTREE_READING) {
        a->listed = true;
        end(f, FLOW_WELL);
    } else if (kind_is_packer(a->kind) && a->entries.n == 0) {
        a->listed = a->single = true;
        end(f, FLOW_WELL);
    } else {
        say(f, "The archive could not be read:");
        say_the_tail(f);
        end(f, FLOW_FAILED);
    }
}

/* The question asked before an archive that unpacks to very much is extracted, both numbers shown. */
static void ask(struct flow *f, enum safe_bomb bomb, uint64_t free_bytes) {
    char unpacked[FMT_SIZE], packed[FMT_SIZE], room[FMT_SIZE];
    fmt_size(f->plan.unpacked, unpacked, sizeof unpacked);
    fmt_size(f->archive->packed, packed, sizeof packed);
    fmt_size(free_bytes, room, sizeof room);
    if (bomb == BOMB_NO_ROOM) {
        say(f, "This archive unpacks to %s, and the folder has only %s free.", unpacked, room);
    } else {
        say(f, "This archive of %s unpacks to %s: more than %u times its size.", packed, unpacked, (unsigned)SAFE_RATIO);
        say(f, "The folder has %s free.", room);
    }
    say(f, "Extract it anyway?");
    f->stage = FLOW_ASKING;
}

/* bsdtar started to extract what the plan wants, into the folder (made first when it is a new one). */
static void start_extracting(struct flow *f) {
    const char *leave[PLAN_LEFT_MAX];
    struct command_extract what = {.archive = f->archive->path, .folder = f->made, .keep = true};
    struct command c;
    f->lines = 0;
    if (f->stem[0] == '\0') {
        snprintf(f->made, sizeof f->made, "%s", f->folder);
    } else if (!place_new_folder(f->folder, f->stem, f->made, sizeof f->made)) {
        say(f, "No new folder could be made (%s) in", strerror(errno));
        say(f, "    %s", f->folder);
        end(f, FLOW_FAILED);
        return;
    }
    f->kept = place_taken(&f->archive->entries, f->made, (const char *const *)f->only, f->onlys);
    what.only = (const char *const *)f->only, what.onlys = f->onlys;
    what.leave = leave, what.leaves = plan_left_names(&f->plan, &f->archive->entries, leave);
    (void)command_extract(&c, f->bsdtar, &what);
    (void)start(f, &c, FLOW_EXTRACTING, -1);
}

/* Why the plan refuses the extraction. */
static void say_the_refusal(struct flow *f) {
    if (f->plan.bad_name) {
        say(f, "Nothing was extracted: %s.", safe_name_words(f->plan.why));
    } else {
        say(f, "Nothing was extracted: more than %u links in this archive point outside the folder.", (unsigned)PLAN_LEFT_MAX);
    }
}

/* The names were read and none was refused: the plan is made, and the archive weighed against the room there is. */
static void weigh(struct flow *f) {
    uint64_t free_bytes = place_free_bytes(f->folder);
    enum safe_bomb bomb;
    plan_make(&f->plan, &f->archive->entries, (const char *const *)f->only, f->onlys);
    if (plan_refused(&f->plan)) {
        say_the_refusal(f);
        end(f, FLOW_FAILED);
        return;
    }
    bomb = safe_bomb(f->plan.unpacked, f->archive->packed, free_bytes);
    if (bomb != BOMB_NONE) {
        ask(f, bomb, free_bytes);
    } else {
        start_extracting(f);
    }
}

/* The pass over the archive's own names ended. */
static void checked(struct flow *f) {
    names_end(&f->names);
    if (f->run.cancelled) {
        say(f, "Cancelled. Nothing was extracted.");
        end(f, FLOW_CANCELLED);
    } else if (runner_code(&f->run) != 0) {
        say(f, "The archive's names could not be read, so nothing was extracted:");
        say_the_tail(f);
        end(f, FLOW_FAILED);
    } else if (f->names.refused) {
        names_verdict(&f->names, f->said[f->lines++], FLOW_LINE);
        end(f, FLOW_FAILED);
    } else {
        weigh(f);
    }
}

/* What an extraction that went well is told with: how many, where, what was kept, what was left out. */
static void say_what_was_extracted(struct flow *f) {
    say(f, "Extracted %u entries into", (unsigned)f->tail.counted);
    say(f, "    %s", f->made);
    if (f->kept != 0) {
        say(f, "%u files were there already and were kept as they were.", (unsigned)f->kept);
    }
    if (f->plan.lefts != 0) {
        say(f, "%u links that point outside the folder were left out:", (unsigned)f->plan.lefts);
    }
    for (uint32_t i = 0; i < f->plan.lefts && i < 3u; i++) {
        say(f, "    %s", entries_name(&f->archive->entries, f->plan.left[i]));
    }
}

/* What each kind of work says when it was cancelled, when its tool failed, and (but for extracting) when it went well. */
struct outcome_words {
    const char *cancelled, *failed, *well;
};

static const struct outcome_words outcomes[] = {
    [FLOW_EXTRACTING] = {"Cancelled. Nothing was removed: what was extracted before is still in",
                         "The extraction stopped with an error. What was extracted before is in", NULL},
    [FLOW_PACKING] = {"Cancelled. The unfinished archive was not removed:",
                      "The archive could not be made. What was written of it is at", "The archive was made:"},
    [FLOW_UNPACKING] = {"Cancelled. The unfinished file was not removed:",
                        "The file could not be unpacked. What was written of it is at", "Unpacked into"},
};

/* The words, and under them the path they are about. */
static void say_of_what_was_made(struct flow *f, const char *words) {
    say(f, "%s", words);
    say(f, "    %s", f->made);
}

/* An extraction, a packing or an unpacking ended. */
static void finished(struct flow *f) {
    const struct outcome_words *words = &outcomes[f->stage];
    if (f->run.cancelled) {
        say_of_what_was_made(f, words->cancelled);
        end(f, FLOW_CANCELLED);
    } else if (runner_code(&f->run) != 0) {
        say_of_what_was_made(f, words->failed);
        say_the_tail(f);
        end(f, FLOW_FAILED);
    } else {
        words->well != NULL ? say_of_what_was_made(f, words->well) : say_what_was_extracted(f);
        end(f, FLOW_WELL);
    }
}

static void take_output(void *ctx, const char *bytes, size_t n) {
    struct flow *f = ctx;
    if (f->stage == FLOW_LISTING) {
        mtree_feed(&f->mtree, bytes, n, &f->archive->entries);
    } else if (f->stage == FLOW_CHECKING) {
        names_feed(&f->names, bytes, n);
    }
}

static void take_errors(void *ctx, const char *bytes, size_t n) {
    struct flow *f = ctx;
    tail_feed(&f->tail, bytes, n);
}

bool flow_poll(struct flow *f, int timeout_ms) {
    const struct runner_sink sink = {take_output, take_errors, f};
    if (!flow_busy(f)) {
        return false;
    }
    if (runner_step(&f->run, timeout_ms, &sink)) {
        return true;
    }
    tail_end(&f->tail);
    if (f->stage == FLOW_LISTING) {
        listed(f);
    } else if (f->stage == FLOW_CHECKING) {
        checked(f);
    } else {
        finished(f);
    }
    return flow_busy(f);
}

void flow_answer(struct flow *f, bool go_on) {
    if (f->stage != FLOW_ASKING) {
        return;
    }
    if (go_on) {
        start_extracting(f);
    } else {
        f->lines = 0;
        say(f, "Nothing was extracted.");
        end(f, FLOW_CANCELLED);
    }
}

void flow_cancel(struct flow *f) {
    if (flow_busy(f)) {
        runner_cancel(&f->run);
    } else {
        flow_answer(f, false);
    }
}

void flow_progress(const struct flow *f, char *out, size_t room) {
    unsigned done = (unsigned)f->tail.counted;
    if (f->stage == FLOW_LISTING) {
        snprintf(out, room, "Reading the archive\u2026 %u entries", (unsigned)f->archive->entries.n);
    } else if (f->stage == FLOW_CHECKING) {
        snprintf(out, room, "Checking the names\u2026 %u", (unsigned)f->names.seen);
    } else if (f->stage == FLOW_EXTRACTING) {
        snprintf(out, room, "Extracting\u2026 %u of %llu", done, (unsigned long long)f->plan.wanted);
    } else if (f->stage == FLOW_PACKING) {
        snprintf(out, room, "Packing\u2026 %u", done);
    } else {
        snprintf(out, room, "%s", f->stage == FLOW_UNPACKING ? "Unpacking\u2026" : "");
    }
}
