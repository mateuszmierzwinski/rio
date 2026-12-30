#define _GNU_SOURCE
#include "progress.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define HEADER "rio-typing-progress 1"
#define NUMBERS_MOST 3u
#define DIGITS_MOST 8u

/* One line of the file taken apart: a word, then a name or up to three numbers. */
struct progress_line {
    char word[12];
    char name[LEARNER_NAME_ROOM];
    uint32_t number[NUMBERS_MOST];
    uint32_t numbers;
};

void progress_init(struct progress *p) {
    memset(p, 0, sizeof *p);
}

int32_t progress_find(const struct progress *p, const char *name) {
    for (uint32_t i = 0; i < p->learners && name != NULL; i++) {
        if (strcmp(p->learner[i].name, name) == 0) {
            return (int32_t)i;
        }
    }
    return PROGRESS_NONE;
}

/* A new learner of that name at the end; PROGRESS_NONE when all places are taken. */
static int32_t add_a_learner(struct progress *p, const char *name) {
    struct progress_learner *l;
    if (p->learners >= PROGRESS_LEARNERS) {
        return PROGRESS_NONE;
    }
    l = &p->learner[p->learners];
    memset(l, 0, sizeof *l);
    snprintf(l->name, sizeof l->name, "%s", name);
    return (int32_t)p->learners++;
}

int32_t progress_use(struct progress *p, const char *name) {
    int32_t which;
    if (!learner_name_ok(name)) {
        return PROGRESS_NONE;
    }
    which = progress_find(p, name);
    if (which == PROGRESS_NONE) {
        which = add_a_learner(p, name);
    }
    if (which != PROGRESS_NONE) {
        p->current = (uint32_t)which;
    }
    return which;
}

struct progress_learner *progress_current(struct progress *p) {
    if (p->learners == 0) {
        (void)progress_use(p, LEARNER_DEFAULT);
    }
    if (p->current >= p->learners) {
        p->current = 0;
    }
    return &p->learner[p->current];
}

bool progress_unlocked(const struct progress_learner *l, uint32_t index) {
    return index == 0 || (index < PROGRESS_LESSONS && l->stars[index - 1u] != 0);
}

void progress_keep_lesson(struct progress_learner *l, uint32_t index, uint32_t stars, uint32_t wpm) {
    if (index >= PROGRESS_LESSONS) {
        return;
    }
    if (stars > l->stars[index]) {
        l->stars[index] = (uint8_t)(stars > PROGRESS_STARS_MOST ? PROGRESS_STARS_MOST : stars);
    }
    if (wpm > l->best_wpm[index]) {
        l->best_wpm[index] = (uint16_t)(wpm > PROGRESS_WPM_MOST ? PROGRESS_WPM_MOST : wpm);
    }
}

bool progress_keep_test(struct progress_learner *l, uint32_t test, uint32_t wpm) {
    if (test >= PROGRESS_TESTS || wpm <= l->test_wpm[test]) {
        return false;
    }
    l->test_wpm[test] = (uint16_t)(wpm > PROGRESS_WPM_MOST ? PROGRESS_WPM_MOST : wpm);
    return true;
}

static uint32_t added(uint32_t count, uint32_t more) {
    uint64_t sum = (uint64_t)count + more;
    return sum > PROGRESS_COUNT_MOST ? PROGRESS_COUNT_MOST : (uint32_t)sum;
}

void progress_add_keys(struct progress_learner *l, const uint32_t *struck, const uint32_t *missed) {
    for (uint32_t ch = KEYSET_FIRST; ch <= KEYSET_LAST; ch++) {
        l->hits[ch] = added(l->hits[ch], struck[ch]);
        l->misses[ch] = added(l->misses[ch], missed[ch]);
    }
}

/* A number of at most eight digits and nothing else. */
static bool number_of(const char *text, uint32_t *out) {
    size_t digits = 0;
    *out = 0;
    while (digits <= DIGITS_MOST && text[digits] >= '0' && text[digits] <= '9') {
        *out = *out * 10u + (uint32_t)(text[digits] - '0');
        digits++;
    }
    return digits >= 1u && digits <= DIGITS_MOST && text[digits] == '\0';
}

/* What stands after a line's word: a name (kept when it is one) and numbers (kept when all of it is numbers). */
static void take_the_rest(struct progress_line *line, char *rest) {
    char *save = NULL;
    if (learner_name_ok(rest)) {
        snprintf(line->name, sizeof line->name, "%s", rest);
    }
    for (char *part = strtok_r(rest, " ", &save); part != NULL; part = strtok_r(NULL, " ", &save)) {
        if (line->numbers >= NUMBERS_MOST || !number_of(part, &line->number[line->numbers])) {
            line->numbers = 0;
            break;
        }
        line->numbers++;
    }
}

/* A line of the file (its end taken off, cut where a byte of no text stands) taken apart. False for one with no word
 * of a line's length before a space; what follows the word may still be neither a name nor numbers. */
static bool take_apart(char *text, struct progress_line *line) {
    char *space = strchr(text, ' ');
    memset(line, 0, sizeof *line);
    if (space == NULL || space == text || (size_t)(space - text) >= sizeof line->word) {
        return false;
    }
    memcpy(line->word, text, (size_t)(space - text));
    take_the_rest(line, space + 1);
    return true;
}

/* A learner's line: a lesson, a test or a key, each inside its bounds. */
static void take_a_learner_line(struct progress_learner *l, const struct progress_line *line) {
    const uint32_t *n = line->number;
    bool lesson = strcmp(line->word, "lesson") == 0 && line->numbers == 3u, test = strcmp(line->word, "test") == 0;
    bool key = strcmp(line->word, "key") == 0 && line->numbers == 3u;
    if (lesson && n[0] >= 1u && n[0] <= PROGRESS_LESSONS && n[1] <= PROGRESS_STARS_MOST && n[2] <= PROGRESS_WPM_MOST) {
        l->stars[n[0] - 1u] = (uint8_t)n[1];
        l->best_wpm[n[0] - 1u] = (uint16_t)n[2];
    } else if (test && line->numbers == 2u && (n[0] == 1u || n[0] == 3u) && n[1] <= PROGRESS_WPM_MOST) {
        l->test_wpm[n[0] == 1u ? 0 : 1] = (uint16_t)n[1];
    } else if (key && n[0] >= KEYSET_FIRST && n[0] <= KEYSET_LAST) {
        l->hits[n[0]] = n[1];
        l->misses[n[0]] = n[2];
    }
}

/* What a parse carries from line to line. */
struct progress_parse {
    struct progress *p;
    int32_t learner;                  /* whose lines follow, or PROGRESS_NONE */
    char current[LEARNER_NAME_ROOM];  /* the name the file says is current */
};

static void take_a_line(struct progress_parse *parse, char *text) {
    struct progress_line line;
    if (!take_apart(text, &line)) {
        return;
    }
    if (strcmp(line.word, "aid") == 0 && line.numbers == 1u && line.number[0] <= 1u) {
        parse->p->aid_hidden = line.number[0] == 0;
    } else if (strcmp(line.word, "current") == 0 && line.name[0] != '\0') {
        memcpy(parse->current, line.name, sizeof parse->current);
    } else if (strcmp(line.word, "learner") == 0) {
        int32_t there = line.name[0] != '\0' ? progress_find(parse->p, line.name) : PROGRESS_NONE;
        bool is_new = line.name[0] != '\0' && there == PROGRESS_NONE;
        parse->learner = is_new ? add_a_learner(parse->p, line.name) : there;
    } else if (parse->learner != PROGRESS_NONE) {
        take_a_learner_line(&parse->p->learner[parse->learner], &line);
    }
}

/* The line of `n` bytes at `text` as a text of its own in `line`. False for one that is too long. */
static bool copy_the_line(const char *text, size_t n, char *line) {
    if (n > PROGRESS_LINE_MAX) {
        return false;
    }
    memcpy(line, text, n);
    line[n] = '\0';
    return true;
}

bool progress_parse(struct progress *p, const char *text, size_t n) {
    struct progress_parse parse = {p, PROGRESS_NONE, ""};
    char line[PROGRESS_LINE_MAX + 1u];
    size_t header = strlen(HEADER);
    int32_t current;
    progress_init(p);
    if (n <= header || n > PROGRESS_FILE_MAX || memcmp(text, HEADER, header) != 0 || text[header] != '\n') {
        return false;
    }
    for (size_t at = header + 1u; at < n;) {
        const char *end = memchr(text + at, '\n', n - at);
        size_t length = end != NULL ? (size_t)(end - (text + at)) : n - at;
        if (copy_the_line(text + at, length, line)) {
            take_a_line(&parse, line);
        }
        at += length + 1u;
    }
    current = progress_find(p, parse.current);
    p->current = current != PROGRESS_NONE ? (uint32_t)current : 0;
    return true;
}

/* A writer into a buffer that remembers whether everything fitted. */
struct progress_out {
    char *text;
    size_t room, length;
    bool full;
};

/* One line of a word and up to three numbers. */
static void put(struct progress_out *out, const char *word, const char *name, const uint32_t *n, uint32_t numbers) {
    char line[PROGRESS_LINE_MAX + 2u];
    int length = name != NULL ? snprintf(line, sizeof line, "%s %s\n", word, name)
                 : numbers == 1u ? snprintf(line, sizeof line, "%s %u\n", word, n[0])
                 : numbers == 2u ? snprintf(line, sizeof line, "%s %u %u\n", word, n[0], n[1])
                                 : snprintf(line, sizeof line, "%s %u %u %u\n", word, n[0], n[1], n[2]);
    if (length <= 0 || (size_t)length >= sizeof line || out->length + (size_t)length >= out->room) {
        out->full = true;
        return;
    }
    memcpy(out->text + out->length, line, (size_t)length + 1u);
    out->length += (size_t)length;
}

/* A learner's lines: only lessons done, tests taken and keys struck are written. */
static void put_a_learner(struct progress_out *out, const struct progress_learner *l) {
    put(out, "learner", l->name, NULL, 0);
    for (uint32_t i = 0; i < PROGRESS_LESSONS; i++) {
        if (l->stars[i] != 0 || l->best_wpm[i] != 0) {
            put(out, "lesson", NULL, (uint32_t[]){i + 1u, l->stars[i], l->best_wpm[i]}, 3);
        }
    }
    for (uint32_t i = 0; i < PROGRESS_TESTS; i++) {
        if (l->test_wpm[i] != 0) {
            put(out, "test", NULL, (uint32_t[]){i == 0 ? 1u : 3u, l->test_wpm[i]}, 2);
        }
    }
    for (uint32_t ch = KEYSET_FIRST; ch <= KEYSET_LAST; ch++) {
        if (l->hits[ch] != 0 || l->misses[ch] != 0) {
            put(out, "key", NULL, (uint32_t[]){ch, l->hits[ch], l->misses[ch]}, 3);
        }
    }
}

size_t progress_format(const struct progress *p, char *out, size_t room) {
    struct progress_out o = {out, room, 0, false};
    int header = room != 0 ? snprintf(out, room, "%s\n", HEADER) : -1;
    if (header <= 0 || (size_t)header >= room) {
        return 0;
    }
    o.length = (size_t)header;
    put(&o, "aid", NULL, (uint32_t[]){p->aid_hidden ? 0u : 1u}, 1);
    if (p->current < p->learners) {
        put(&o, "current", p->learner[p->current].name, NULL, 0);
    }
    for (uint32_t i = 0; i < p->learners; i++) {
        put_a_learner(&o, &p->learner[i]);
    }
    return o.full ? 0 : o.length;
}

bool progress_path(const char *home, char *path, size_t room) {
    int written = -1;
    if (room == 0) {
        return false;
    }
    if (home != NULL && home[0] == '/') {
        written = snprintf(path, room, "%s/.config/rio/typing/progress", home);
    }
    if (written < 0 || (size_t)written >= room) {
        path[0] = '\0';
        return false;
    }
    return true;
}

/* Everything of an open file, up to one byte more than a progress file may have; how many, or -1. */
static ssize_t read_whole(int fd, char *text, size_t room) {
    size_t have = 0;
    while (have < room) {
        ssize_t n = read(fd, text + have, room - have);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0) {
            return -1;
        }
        if (n == 0) {
            break;
        }
        have += (size_t)n;
    }
    return (ssize_t)have;
}

bool progress_read(struct progress *p, const char *path) {
    static char text[PROGRESS_FILE_MAX + 1u];
    struct stat is;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    ssize_t n = -1;
    progress_init(p);
    if (fd < 0) {
        return false;
    }
    if (fstat(fd, &is) == 0 && S_ISREG(is.st_mode)) {
        n = read_whole(fd, text, sizeof text);
    }
    close(fd);
    return n > 0 && (size_t)n <= PROGRESS_FILE_MAX && progress_parse(p, text, (size_t)n);
}

/* Every directory above the file at `path` made for the person alone, when it is not there. */
static bool make_the_directories(const char *path) {
    char upto[PROGRESS_PATH_MAX];
    size_t length = strlen(path);
    if (length >= sizeof upto) {
        return false;
    }
    memcpy(upto, path, length + 1u);
    for (size_t i = 1; i < length; i++) {
        if (upto[i] != '/') {
            continue;
        }
        upto[i] = '\0';
        if (mkdir(upto, 0700) != 0 && errno != EEXIST) {
            return false;
        }
        upto[i] = '/';
    }
    return true;
}

/* The text written to a file made new at `path` and brought to the disk. */
static bool write_new(const char *path, const char *text, size_t length) {
    int fd;
    size_t done = 0;
    bool ok = true;
    (void)unlink(path); /* whatever stands under the name, a link too, is not written into */
    fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
        return false;
    }
    while (ok && done < length) {
        ssize_t n = write(fd, text + done, length - done);
        ok = n > 0 || (n < 0 && errno == EINTR);
        done += n > 0 ? (size_t)n : 0;
    }
    ok = ok && fsync(fd) == 0;
    return close(fd) == 0 && ok;
}

bool progress_write(const struct progress *p, const char *path) {
    static char text[PROGRESS_FILE_MAX];
    char fresh[PROGRESS_PATH_MAX + 8u];
    size_t length = progress_format(p, text, sizeof text);
    int named = snprintf(fresh, sizeof fresh, "%s.new", path);
    if (length == 0 || named < 0 || (size_t)named >= sizeof fresh || !make_the_directories(path)) {
        return false;
    }
    if (write_new(fresh, text, length) && rename(fresh, path) == 0) {
        return true;
    }
    (void)unlink(fresh);
    return false;
}
