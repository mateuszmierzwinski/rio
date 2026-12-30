/* progress: learners, what is kept, the file's text there and back, and the file on the disk. */
#include "progress.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"

static struct progress p, q;
static char text[PROGRESS_FILE_MAX];

static void test_learners(void) {
    progress_init(&p);
    CHECK(p.learners == 0 && progress_find(&p, "Ada") == PROGRESS_NONE);
    CHECK(strcmp(progress_current(&p)->name, LEARNER_DEFAULT) == 0 && p.learners == 1);
    CHECK(progress_use(&p, "Ada") == 1 && p.current == 1 && progress_use(&p, "Learner") == 0 && p.current == 0);
    CHECK(progress_use(&p, "Ada") == 1 && p.learners == 2);
}

static void test_learners_that_cannot_be(void) {
    char name[LEARNER_NAME_ROOM];
    progress_init(&p);
    CHECK(progress_use(&p, "../x") == PROGRESS_NONE && progress_use(&p, "") == PROGRESS_NONE && progress_use(&p, NULL) == PROGRESS_NONE);
    for (uint32_t i = 0; i < PROGRESS_LEARNERS; i++) {
        snprintf(name, sizeof name, "L%u", i);
        CHECK(progress_use(&p, name) == (int32_t)i);
    }
    CHECK(progress_use(&p, "OneMore") == PROGRESS_NONE && p.learners == PROGRESS_LEARNERS && p.current == PROGRESS_LEARNERS - 1u);
    p.current = 99;
    CHECK(progress_current(&p) == &p.learner[0]);
}

static void test_what_is_kept(void) {
    struct progress_learner *l;
    uint32_t struck[KEYSET_CODES] = {0}, missed[KEYSET_CODES] = {0};
    progress_init(&p);
    l = progress_current(&p);
    CHECK(progress_unlocked(l, 0) && !progress_unlocked(l, 1));
    progress_keep_lesson(l, 0, 2, 20);
    progress_keep_lesson(l, 0, 1, 30); /* fewer stars do not take stars away; a better speed is kept */
    CHECK(l->stars[0] == 2 && l->best_wpm[0] == 30 && progress_unlocked(l, 1) && !progress_unlocked(l, 2));
    CHECK(progress_keep_test(l, 0, 40) && !progress_keep_test(l, 0, 40) && !progress_keep_test(l, 0, 12) && l->test_wpm[0] == 40);
    struck['f'] = 7, missed['f'] = 2;
    progress_add_keys(l, struck, missed);
    progress_add_keys(l, struck, missed);
    CHECK(l->hits['f'] == 14 && l->misses['f'] == 4);
}

static void test_what_is_out_of_bounds_is_not_kept(void) {
    struct progress_learner *l;
    uint32_t struck[KEYSET_CODES] = {0}, missed[KEYSET_CODES] = {0};
    progress_init(&p);
    l = progress_current(&p);
    progress_keep_lesson(l, PROGRESS_LESSONS, 3, 50);
    progress_keep_lesson(l, 1, 99, 100000);
    CHECK(l->stars[1] == PROGRESS_STARS_MOST && l->best_wpm[1] == PROGRESS_WPM_MOST);
    CHECK(!progress_keep_test(l, PROGRESS_TESTS, 50) && progress_keep_test(l, 1, 70000) && l->test_wpm[1] == PROGRESS_WPM_MOST);
    CHECK(!progress_unlocked(l, PROGRESS_LESSONS + 5u));
    struck['a'] = UINT32_MAX, missed['a'] = PROGRESS_COUNT_MOST;
    progress_add_keys(l, struck, missed);
    progress_add_keys(l, struck, missed);
    CHECK(l->hits['a'] == PROGRESS_COUNT_MOST && l->misses['a'] == PROGRESS_COUNT_MOST);
}

/* Two learners with everything a file can say of them. */
static void fill(struct progress *into) {
    struct progress_learner *l;
    progress_init(into);
    (void)progress_use(into, "Ada");
    l = progress_current(into);
    progress_keep_lesson(l, 0, 3, 24);
    progress_keep_lesson(l, 27, 1, 999);
    (void)progress_keep_test(l, 0, 31);
    (void)progress_keep_test(l, 1, 28);
    l->hits['f'] = 340, l->misses['f'] = 12, l->hits[' '] = 5, l->misses['~'] = PROGRESS_COUNT_MOST;
    (void)progress_use(into, "Grace7");
    progress_current(into)->hits['J'] = 1;
    into->aid_hidden = true;
}

static void test_the_text_there_and_back(void) {
    size_t length;
    fill(&p);
    length = progress_format(&p, text, sizeof text);
    CHECK(length != 0 && strlen(text) == length && strstr(text, "rio-typing-progress 1\naid 0\ncurrent Grace7\nlearner Ada\n") == text);
    CHECK(strstr(text, "lesson 1 3 24\n") != NULL && strstr(text, "test 3 28\n") != NULL && strstr(text, "key 102 340 12\n") != NULL);
    CHECK(progress_parse(&q, text, length) && memcmp(&p, &q, sizeof p) == 0);
}

static void test_a_text_that_does_not_fit(void) {
    char small[40];
    fill(&p);
    CHECK(progress_format(&p, small, sizeof small) == 0 && progress_format(&p, small, 0) == 0 && progress_format(&p, small, 5) == 0);
}

/* A file with one good lesson, one good key, and every kind of line that must be left out. */
static const char *const file_with_bad_lines = "rio-typing-progress 1\n"
    "lesson 1 3 20\n"   /* before any learner */
    "learner Ada\n"
    "lesson 2 3 20\n"
    "lesson 0 3 20\n"   /* no such lesson */
    "lesson 33 1 20\n"
    "lesson 3 4 20\n"   /* too many stars */
    "lesson 4 1 1000\n" /* too fast to be kept */
    "lesson 5 1\n"      /* a number short */
    "lesson 6 1 2 3\n"  /* a number over */
    "lesson 7 -1 20\n"
    "lesson 8 1 0x14\n"
    "test 2 50\n"       /* no such test */
    "key 31 5 5\n"      /* no such key */
    "key 127 5 5\n"
    "key 65 123456789 1\n" /* a number too long */
    "aid 2\n"
    "nonsense 1 2 3\n"
    "\n"
    "learner ../../etc\n" /* no name: what follows is nobody's */
    "lesson 9 1 20\n"
    "learner Ada\n"       /* the same learner again: goes on, is not doubled */
    "key 66 9 1\n";

static void test_bad_lines_are_left_out(void) {
    const char *file = file_with_bad_lines;
    CHECK(progress_parse(&p, file, strlen(file)) && p.learners == 1 && !p.aid_hidden && p.current == 0);
    CHECK(p.learner[0].stars[1] == 3 && p.learner[0].best_wpm[1] == 20 && p.learner[0].hits['B'] == 9);
    for (uint32_t i = 0; i < PROGRESS_LESSONS; i++) {
        CHECK(i == 1 || (p.learner[0].stars[i] == 0 && p.learner[0].best_wpm[i] == 0));
    }
    CHECK(p.learner[0].hits['A'] == 0 && p.learner[0].test_wpm[0] == 0 && p.learner[0].test_wpm[1] == 0);
}

static void test_what_is_no_progress_file(void) {
    fill(&p);
    CHECK(!progress_parse(&p, "", 0) && p.learners == 0);
    CHECK(!progress_parse(&p, "rio-typing-progress 2\nlearner Ada\n", 34) && p.learners == 0);
    CHECK(!progress_parse(&p, "rio-typing-progress 1", 21) && !progress_parse(&p, "learner Ada\n", 12));
    CHECK(progress_parse(&p, "rio-typing-progress 1\n\n", 23) && p.learners == 0);
}

static void test_the_path(void) {
    char path[PROGRESS_PATH_MAX], small[16] = "x";
    CHECK(progress_path("/home/ada", path, sizeof path) && strcmp(path, "/home/ada/.config/rio/typing/progress") == 0);
    CHECK(!progress_path(NULL, path, sizeof path) && path[0] == '\0' && !progress_path("home", path, sizeof path));
    CHECK(!progress_path("", path, sizeof path) && !progress_path("/home/ada", small, sizeof small) && small[0] == '\0');
    CHECK(!progress_path("/home/ada", small, 0));
}

static void test_the_file_on_the_disk(void) {
    char home[PROGRESS_PATH_MAX - 64u], path[PROGRESS_PATH_MAX], fresh[PROGRESS_PATH_MAX + 8u];
    struct stat is;
    const char *tmp = getenv("TEST_TMPDIR");
    snprintf(home, sizeof home, "%s/typing-progress-XXXXXX", tmp != NULL ? tmp : "/tmp");
    CHECK(mkdtemp(home) != NULL && progress_path(home, path, sizeof path));
    CHECK(!progress_read(&q, path) && q.learners == 0); /* not there yet */
    fill(&p);
    CHECK(progress_write(&p, path) && progress_read(&q, path) && memcmp(&p, &q, sizeof p) == 0);
    CHECK(stat(path, &is) == 0 && (is.st_mode & 0777) == 0600);
    snprintf(fresh, sizeof fresh, "%s.new", path);
    CHECK(stat(fresh, &is) != 0); /* nothing is left beside it */
    p.aid_hidden = false;
    CHECK(progress_write(&p, path) && progress_read(&q, path) && !q.aid_hidden); /* written over */
}

static void test_a_file_that_cannot_be_written(void) {
    static char longer[PROGRESS_PATH_MAX + 64u];
    fill(&p);
    memset(longer, 'a', sizeof longer - 1u);
    longer[0] = '/';
    CHECK(!progress_write(&p, longer) && !progress_write(&p, "/proc/no/such/place/progress"));
    CHECK(!progress_read(&q, "/") && q.learners == 0); /* a directory is no file */
}

int main(void) {
    RUN(test_learners);
    RUN(test_learners_that_cannot_be);
    RUN(test_what_is_kept);
    RUN(test_what_is_out_of_bounds_is_not_kept);
    RUN(test_the_text_there_and_back);
    RUN(test_a_text_that_does_not_fit);
    RUN(test_bad_lines_are_left_out);
    RUN(test_what_is_no_progress_file);
    RUN(test_the_path);
    RUN(test_the_file_on_the_disk);
    RUN(test_a_file_that_cannot_be_written);
    return check_failures != 0;
}
