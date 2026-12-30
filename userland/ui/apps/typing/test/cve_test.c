/* The adversarial cases (CLAUDE.md Rule 25). The tutor's class is a
 * desktop program that keeps a file of its own under the person's home and
 * takes keys from the desktop. What an attacker controls: the bytes of the
 * progress file, what stands in the file's place (a link, a directory, a
 * pipe), the home directory's name, a learner's name, and the key numbers.
 * The classes checked: reads and writes out of bounds while parsing
 * (CWE-125, CWE-787), numbers that overflow (CWE-190), following a link
 * when writing (CWE-59), a name used as a path (CWE-22), and work without
 * end on a hostile file (CWE-400). */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "app.h"
#include "check.h"
#include "compose.h"
#include "keys.h"
#include "progress.h"
#include "weak.h"

static struct progress p;
static char big[PROGRESS_FILE_MAX + 4096u];
static char home[PROGRESS_PATH_MAX - 64u], path[PROGRESS_PATH_MAX];

static void a_home_of_its_own(void) {
    const char *tmp = getenv("TEST_TMPDIR");
    snprintf(home, sizeof home, "%s/typing-cve-XXXXXX", tmp != NULL ? tmp : "/tmp");
    CHECK(mkdtemp(home) != NULL && progress_path(home, path, sizeof path));
}

static bool put_file(const char *at, const char *bytes, size_t n) {
    FILE *f = fopen(at, "wb");
    bool ok = f != NULL && fwrite(bytes, 1, n, f) == n;
    return f != NULL && fclose(f) == 0 && ok;
}

/* Every count of every learner inside its bounds, whatever was read. */
static bool is_sane(const struct progress *q) {
    bool sane = q->learners <= PROGRESS_LEARNERS && (q->learners == 0 || q->current < q->learners);
    for (uint32_t i = 0; i < q->learners; i++) {
        const struct progress_learner *l = &q->learner[i];
        sane = sane && learner_name_ok(l->name) && l->test_wpm[0] <= PROGRESS_WPM_MOST && l->test_wpm[1] <= PROGRESS_WPM_MOST;
        for (uint32_t n = 0; n < PROGRESS_LESSONS; n++) {
            sane = sane && l->stars[n] <= PROGRESS_STARS_MOST && l->best_wpm[n] <= PROGRESS_WPM_MOST;
        }
        for (uint32_t ch = 0; ch < KEYSET_CODES; ch++) {
            sane = sane && l->hits[ch] <= PROGRESS_COUNT_MOST && l->misses[ch] <= PROGRESS_COUNT_MOST;
        }
    }
    return sane;
}

static void test_overlong_lines(void) {
    size_t n = (size_t)snprintf(big, sizeof big, "rio-typing-progress 1\nlearner Ada\nlesson 1 3 ");
    memset(big + n, '9', 2000);
    n += 2000;
    n += (size_t)snprintf(big + n, sizeof big - n, "\nlearner ");
    memset(big + n, 'A', 3000);
    n += 3000;
    n += (size_t)snprintf(big + n, sizeof big - n, "\nlesson 2 2 15\n");
    CHECK(progress_parse(&p, big, n) && is_sane(&p) && p.learners == 1);
    CHECK(p.learner[0].stars[0] == 0 && p.learner[0].stars[1] == 2); /* the long lines are left out, the rest is read */
}

static void test_huge_numbers(void) {
    const char *file = "rio-typing-progress 1\nlearner Ada\n"
                       "lesson 4294967297 1 1\nlesson 1 4294967299 1\nlesson 1 1 4294967297\n"
                       "lesson 99999999 3 999\nkey 99999999 1 1\nkey 4294967393 5 5\n"
                       "key 97 99999999999999999999 1\nkey 98 99999999 99999999\ntest 1 99999999\ntest 4294967297 5\n"
                       "aid 4294967296\naid 18446744073709551617\n";
    CHECK(progress_parse(&p, file, strlen(file)) && is_sane(&p) && p.learners == 1 && !p.aid_hidden);
    CHECK(p.learner[0].stars[0] == 0 && p.learner[0].hits['a'] == 0 && p.learner[0].hits['b'] == PROGRESS_COUNT_MOST);
    CHECK(p.learner[0].test_wpm[0] == 0);
}

static void test_binary_garbage(void) {
    uint32_t x = 12345;
    size_t header = (size_t)snprintf(big, sizeof big, "rio-typing-progress 1\n");
    for (uint32_t round = 0; round < 200; round++) {
        for (size_t i = header; i < 4096; i++) {
            x = x * 1664525u + 1013904223u;
            big[i] = (char)(x >> 24);
        }
        CHECK(progress_parse(&p, big, 4096) && is_sane(&p));
        CHECK(!progress_parse(&p, big + header, 4096 - header) && p.learners == 0); /* without the first line: nothing */
    }
}

/* Valid lines with one byte changed at a time: whatever comes of it stays inside the bounds. */
static void test_every_byte_of_a_good_file_spoiled(void) {
    const char *good = "rio-typing-progress 1\naid 0\ncurrent Ada\nlearner Ada\nlesson 3 2 14\ntest 1 31\nkey 102 340 12\n";
    static const char spoil[] = {'\0', '\n', ' ', '9', '-', '/', (char)0xff};
    size_t n = strlen(good);
    for (size_t at = 0; at < n; at++) {
        for (size_t s = 0; s < sizeof spoil; s++) {
            memcpy(big, good, n);
            big[at] = spoil[s];
            (void)progress_parse(&p, big, n);
            CHECK(is_sane(&p));
        }
    }
}

static void test_too_many_learners_and_too_much_file(void) {
    size_t n = (size_t)snprintf(big, sizeof big, "rio-typing-progress 1\n");
    for (uint32_t i = 0; i < 500; i++) {
        n += (size_t)snprintf(big + n, sizeof big - n, "learner L%u\nlesson 1 1 %u\n", i, i);
    }
    CHECK(progress_parse(&p, big, n) && p.learners == PROGRESS_LEARNERS && is_sane(&p));
    CHECK(p.learner[PROGRESS_LEARNERS - 1u].best_wpm[0] == PROGRESS_LEARNERS - 1u); /* the ninth's lines went to nobody */
    memset(big, 'a', sizeof big);
    memcpy(big, "rio-typing-progress 1\n", 22);
    CHECK(!progress_parse(&p, big, PROGRESS_FILE_MAX + 1u) && p.learners == 0);
    a_home_of_its_own();
    CHECK(progress_write(&p, path) && put_file(path, big, sizeof big));
    CHECK(!progress_read(&p, path) && p.learners == 0); /* larger than a progress file may be: not read */
}

/* A link in the file's place, and in the place of the file written beside it: neither is followed. */
static void test_a_link_in_the_files_place(void) {
    char victim[PROGRESS_PATH_MAX], fresh[PROGRESS_PATH_MAX + 8u], kept[64] = "";
    struct stat is;
    FILE *f;
    a_home_of_its_own();
    progress_init(&p);
    (void)progress_use(&p, "Ada");
    CHECK(progress_write(&p, path) && unlink(path) == 0); /* the directories are there now */
    snprintf(victim, sizeof victim, "%s/victim", home);
    snprintf(fresh, sizeof fresh, "%s.new", path);
    CHECK(put_file(victim, "rio-typing-progress 1\nlearner Eve\n", 34));
    CHECK(symlink(victim, path) == 0 && symlink(victim, fresh) == 0);
    CHECK(!progress_read(&p, path) && p.learners == 0); /* not read through the link */
    (void)progress_use(&p, "Ada");
    CHECK(progress_write(&p, path));
    CHECK(lstat(path, &is) == 0 && S_ISREG(is.st_mode) && lstat(fresh, &is) != 0);
    f = fopen(victim, "rb");
    CHECK(f != NULL && fread(kept, 1, sizeof kept - 1u, f) == 34 && fclose(f) == 0);
    CHECK(strcmp(kept, "rio-typing-progress 1\nlearner Eve\n") == 0); /* what the links led to is as it was */
    CHECK(progress_read(&p, path) && strcmp(p.learner[0].name, "Ada") == 0);
}

/* A directory, and a pipe nobody writes to, in the file's place: no read, and no wait without end. */
static void test_what_is_no_plain_file(void) {
    a_home_of_its_own();
    progress_init(&p);
    CHECK(progress_write(&p, path) && unlink(path) == 0 && mkdir(path, 0700) == 0);
    CHECK(!progress_read(&p, path) && !progress_write(&p, path)); /* a directory is not renamed over */
    CHECK(rmdir(path) == 0 && mkfifo(path, 0600) == 0);
    CHECK(!progress_read(&p, path) && p.learners == 0);
    CHECK(progress_write(&p, path) && progress_read(&p, path)); /* the pipe is replaced by a file */
}

static void test_a_name_is_never_a_path(void) {
    static const char *const hostile[] = {"..", ".", "../../etc/passwd", "/etc/passwd", "a/b", "a\\b", "", " ", "a b",
                                          "name\nlearner Eve", "%s%s%n", "~root", "a\tb", "0123456789abcdefg", "caf\xc3\xa9"};
    progress_init(&p);
    for (size_t i = 0; i < sizeof hostile / sizeof hostile[0]; i++) {
        CHECK(!learner_name_ok(hostile[i]) && progress_use(&p, hostile[i]) == PROGRESS_NONE);
    }
    CHECK(p.learners == 0);
    CHECK(!progress_path("relative/home", path, sizeof path) && !progress_path("", path, sizeof path));
    memset(big, 'h', PROGRESS_PATH_MAX * 2u);
    big[0] = '/';
    big[PROGRESS_PATH_MAX * 2u] = '\0';
    CHECK(!progress_path(big, path, sizeof path) && path[0] == '\0'); /* a home too long for a path: none, not a cut one */
}

/* A learner's name typed on the learner screen can hold nothing but letters and digits, whatever keys arrive. */
static void test_hostile_keys(void) {
    static struct app app;
    progress_init(&p);
    app_init(&app, &p, 1);
    app_item(&app, APP_ITEM_LEARNER);
    for (uint32_t keysym = 0; keysym < 0x400u; keysym++) {
        (void)app_key(&app, keysym, 0);
    }
    (void)app_key(&app, 0xffffffffu, 0);
    (void)app_key(&app, 0x0100002fu, 0);
    CHECK(app.screen == APP_LEARNER && learner_name_ok(app.name) && strlen(app.name) == LEARNER_NAME_MAX);
    app_item(&app, APP_ITEM_LESSONS);
    (void)app_key(&app, KEY_RETURN, 0);
    (void)app_key(&app, KEY_RETURN, 0);
    for (uint32_t keysym = 0; keysym < 0x10000u; keysym += 7u) {
        if (keysym != KEY_ESCAPE) {
            (void)app_key(&app, keysym, (int64_t)keysym);
        }
    }
    CHECK(app.drill.at <= app.drill.length && app.tally.hits + app.tally.misses <= 0x10000u);
}

/* Counts at their most do not wrap, and weights made from them stay weights. */
static void test_counts_that_cannot_grow(void) {
    static uint32_t all[KEYSET_CODES], weight[KEYSET_CODES];
    struct keyset keys = course_keys(COURSE_LESSONS - 1u);
    struct compose_request request = {keys, weight, 9, 300};
    struct progress_learner *l;
    char text[512];
    progress_init(&p);
    l = progress_current(&p);
    for (uint32_t ch = 0; ch < KEYSET_CODES; ch++) {
        all[ch] = UINT32_MAX;
    }
    progress_add_keys(l, all, all);
    progress_add_keys(l, all, all);
    CHECK(is_sane(&p));
    weak_weights(all, all, &keys, weight);
    CHECK(compose_text(&request, text, sizeof text) <= 300 && keyset_covers(&keys, text));
}

int main(void) {
    RUN(test_overlong_lines);
    RUN(test_huge_numbers);
    RUN(test_binary_garbage);
    RUN(test_every_byte_of_a_good_file_spoiled);
    RUN(test_too_many_learners_and_too_much_file);
    RUN(test_a_link_in_the_files_place);
    RUN(test_what_is_no_plain_file);
    RUN(test_a_name_is_never_a_path);
    RUN(test_hostile_keys);
    RUN(test_counts_that_cannot_grow);
    return check_failures != 0;
}
