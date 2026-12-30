#define _GNU_SOURCE
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "flow.h"

#define ZIP "PK\x03\x04\n"
#define TWO_FILES ZIP "M #mtree\nM ./a.txt time=5.0 type=file size=10\nM ./dir/b.txt time=6.0 type=file size=20\n" \
                      "T a.txt\nT dir/b.txt\nX x a.txt\nX x dir/b.txt\n"

static char fake[PATH_MAX]; /* the stand-in for bsdtar */
static char tmp[512];       /* this test's own folder */
static char archive_path[1024];

static void a_folder_for_this_test(const char *name) {
    snprintf(tmp, sizeof tmp, "%s/flow-%s-%d", getenv("TEST_TMPDIR") != NULL ? getenv("TEST_TMPDIR") : "/tmp", name, (int)getpid());
    CHECK(mkdir(tmp, 0755) == 0);
}

static void write_file(const char *path, const char *text) {
    FILE *file = fopen(path, "wb");
    CHECK(file != NULL && fwrite(text, 1, strlen(text), file) == strlen(text));
    if (file != NULL) {
        fclose(file);
    }
}

/* The file's text, at most 4095 bytes of it; "" when it is not there. */
static const char *read_file(const char *path) {
    static char text[4096];
    FILE *file = fopen(path, "rb");
    size_t n = file != NULL ? fread(text, 1, sizeof text - 1u, file) : 0;
    text[n] = '\0';
    if (file != NULL) {
        fclose(file);
    }
    return text;
}

/* An "archive" named `name` in the test's folder, holding the script. */
static const char *an_archive(const char *name, const char *script) {
    snprintf(archive_path, sizeof archive_path, "%s/%s", tmp, name);
    write_file(archive_path, script);
    return archive_path;
}

/* The words the stand-in was last asked to extract with, one a line. */
static const char *the_words(void) {
    char path[1100];
    snprintf(path, sizeof path, "%s.words", archive_path);
    return read_file(path);
}

static void drive(struct flow *f) {
    while (flow_poll(f, 100)) {
    }
}

/* Whether any line the flow said holds these words. */
static bool said(const struct flow *f, const char *words) {
    for (uint32_t i = 0; i < f->lines; i++) {
        if (strstr(f->said[i], words) != NULL) {
            return true;
        }
    }
    return false;
}

/* Opens the archive and waits for its listing. */
static void open_it(struct flow *f, struct archive *a, const char *path) {
    flow_init(f, fake, "/bin/cat");
    archive_init(a);
    (void)flow_open(f, a, path);
    drive(f);
}

/* The same for a flow and an archive that were used before: what they held is let go first. */
static void open_another(struct flow *f, struct archive *a, const char *path) {
    flow_free(f);
    archive_free(a);
    open_it(f, a, path);
}

static void test_an_archive_opens(void) {
    struct flow f;
    struct archive a;
    a_folder_for_this_test("open");
    open_it(&f, &a, an_archive("two.zip", TWO_FILES));
    CHECK(f.stage == FLOW_ENDED && f.end == FLOW_WELL && f.lines == 0);
    CHECK(a.listed && !a.single && a.kind == KIND_ZIP && a.entries.n == 2 && a.entries.unpacked == 30 && a.packed == strlen(TWO_FILES));
    CHECK(strcmp(entries_name(&a.entries, 1), "dir/b.txt") == 0);
    flow_free(&f);
    archive_free(&a);
}

static void test_what_does_not_open(void) {
    struct flow f;
    struct archive a;
    char missing[1024];
    a_folder_for_this_test("noopen");
    open_it(&f, &a, an_archive("text.zip", "only text, whatever its name says\n"));
    CHECK(f.end == FLOW_FAILED && !a.listed && said(&f, "not an archive"));
    snprintf(missing, sizeof missing, "%s/missing.zip", tmp);
    open_it(&f, &a, missing);
    CHECK(f.end == FLOW_FAILED && said(&f, "cannot be read"));
    open_it(&f, &a, an_archive("broken.zip", ZIP "E list 1\nM #mtree\n"));
    CHECK(f.end == FLOW_FAILED && !a.listed && said(&f, "could not be read"));
    flow_init(&f, "/no/such/bsdtar", "/bin/cat");
    CHECK(!flow_open(&f, &a, an_archive("fine.zip", TWO_FILES)) && f.end == FLOW_FAILED && said(&f, "could not be started"));
    CHECK(!flow_extract(&f, &a, tmp, NULL, NULL, 0) && said(&f, "No archive is open"));
    flow_free(&f);
    archive_free(&a);
}

static void test_everything_is_extracted_and_nothing_written_over(void) {
    struct flow f;
    struct archive a;
    char there[1024], progress[FLOW_LINE];
    a_folder_for_this_test("extract");
    open_it(&f, &a, an_archive("two.zip", TWO_FILES));
    snprintf(there, sizeof there, "%s/a.txt", tmp);
    write_file(there, "mine");
    CHECK(flow_extract(&f, &a, tmp, NULL, NULL, 0) && f.stage == FLOW_CHECKING);
    flow_progress(&f, progress, sizeof progress);
    CHECK(strstr(progress, "Checking") != NULL);
    drive(&f);
    CHECK(f.stage == FLOW_ENDED && f.end == FLOW_WELL && said(&f, "Extracted 2 entries") && said(&f, "1 files were there already"));
    CHECK(strstr(the_words(), "\n-k\n") != NULL && strstr(the_words(), "\n-P\n") == NULL && strstr(the_words(), "\n--\n") == NULL);
    CHECK(strstr(the_words(), "--no-same-owner\n--no-same-permissions\n") != NULL);
    flow_free(&f);
    archive_free(&a);
}

static void test_only_what_is_selected(void) {
    struct flow f;
    struct archive a;
    char **only = calloc(2, sizeof *only);
    a_folder_for_this_test("selected");
    open_it(&f, &a, an_archive("two.zip", TWO_FILES));
    only[0] = strdup("dir"), only[1] = strdup("-odd*");
    CHECK(flow_extract(&f, &a, tmp, NULL, only, 2));
    drive(&f);
    CHECK(f.end == FLOW_WELL && strstr(the_words(), "\n--\n./dir\n./-odd\\*\n") != NULL && f.only == NULL);
    flow_free(&f);
    archive_free(&a);
}

static void test_a_name_that_climbs_out_refuses_it_all(void) {
    struct flow f;
    struct archive a;
    a_folder_for_this_test("slip");
    open_it(&f, &a, an_archive("slip.zip", ZIP "M #mtree\nM ./good.txt type=file size=1\nM ./evil.sh type=file size=1\n"
                                               "T good.txt\nT ../../evil.sh\nX x good.txt\n"));
    CHECK(a.listed && a.entries.n == 2); /* the listing shows nothing wrong: its writer tidied the name */
    CHECK(flow_extract(&f, &a, tmp, NULL, NULL, 0));
    drive(&f);
    CHECK(f.end == FLOW_FAILED && said(&f, "Nothing was extracted") && said(&f, "../../evil.sh"));
    CHECK(the_words()[0] == '\0'); /* bsdtar was never asked to extract */
    flow_free(&f);
    archive_free(&a);
}

static void test_a_link_pointing_outside_is_left_out(void) {
    struct flow f;
    struct archive a;
    a_folder_for_this_test("link");
    open_it(&f, &a, an_archive("link.zip", ZIP "M #mtree\nM ./a.txt type=file size=1\nM ./pass[1] type=link link=/etc/passwd\n"
                                               "T a.txt\nT pass[1]\nX x a.txt\n"));
    CHECK(flow_extract(&f, &a, tmp, NULL, NULL, 0));
    drive(&f);
    CHECK(f.end == FLOW_WELL && said(&f, "left out") && said(&f, "pass[1]"));
    CHECK(strstr(the_words(), "\n--exclude\n^pass\\[1\\]$\n") != NULL);
    flow_free(&f);
    archive_free(&a);
}

static void test_a_bomb_is_asked_about(void) {
    static const char bomb[] = ZIP "M #mtree\nM ./zeros type=file size=5000000000000000\nT zeros\nX x zeros\n";
    struct flow f;
    struct archive a;
    a_folder_for_this_test("bomb");
    open_it(&f, &a, an_archive("bomb.zip", bomb));
    CHECK(flow_extract(&f, &a, tmp, NULL, NULL, 0));
    drive(&f);
    CHECK(f.stage == FLOW_ASKING && said(&f, "4.4 PiB") && said(&f, "Extract it anyway?") && the_words()[0] == '\0');
    flow_answer(&f, false);
    CHECK(f.stage == FLOW_ENDED && f.end == FLOW_CANCELLED && said(&f, "Nothing was extracted") && the_words()[0] == '\0');
    CHECK(flow_extract(&f, &a, tmp, NULL, NULL, 0));
    drive(&f);
    flow_answer(&f, true);
    drive(&f);
    CHECK(f.end == FLOW_WELL && said(&f, "Extracted 1 entries") && the_words()[0] != '\0');
    flow_free(&f);
    archive_free(&a);
}

static void test_cancelling_removes_nothing(void) {
    struct flow f;
    struct archive a;
    char progress[FLOW_LINE];
    a_folder_for_this_test("cancel");
    open_it(&f, &a, an_archive("slow.zip", TWO_FILES "S extract\n"));
    CHECK(flow_extract(&f, &a, tmp, NULL, NULL, 0));
    while (flow_poll(&f, 50) && f.tail.counted < 2) {
    }
    CHECK(f.stage == FLOW_EXTRACTING && flow_busy(&f));
    flow_progress(&f, progress, sizeof progress);
    CHECK(strstr(progress, "2 of 2") != NULL);
    flow_cancel(&f);
    drive(&f);
    CHECK(f.stage == FLOW_ENDED && f.end == FLOW_CANCELLED && said(&f, "Nothing was removed") && said(&f, tmp));
    flow_free(&f);
    archive_free(&a);
}

static void test_a_failed_extraction_says_why(void) {
    struct flow f;
    struct archive a;
    a_folder_for_this_test("fail");
    open_it(&f, &a, an_archive("bad.zip", TWO_FILES "X bsdtar: dir/b.txt: Truncated ZIP file data\nE extract 1\n"));
    CHECK(flow_extract(&f, &a, tmp, NULL, NULL, 0));
    drive(&f);
    CHECK(f.end == FLOW_FAILED && said(&f, "stopped with an error") && said(&f, "Truncated ZIP file data"));
    open_another(&f, &a, an_archive("names.zip", TWO_FILES "E names 1\n"));
    CHECK(flow_extract(&f, &a, tmp, NULL, NULL, 0));
    drive(&f);
    CHECK(f.end == FLOW_FAILED && said(&f, "names could not be read") && the_words()[0] == '\0');
    flow_free(&f);
    archive_free(&a);
}

static void test_a_single_packed_file(void) {
    static const char packed[] = "\x1f\x8b\nE list 1\n";
    struct flow f;
    struct archive a;
    char out[1024];
    a_folder_for_this_test("single");
    open_it(&f, &a, an_archive("notes.txt.gz", packed));
    CHECK(f.end == FLOW_WELL && a.listed && a.single && a.kind == KIND_GZIP);
    CHECK(flow_extract_here(&f, &a) && f.stage == FLOW_UNPACKING);
    drive(&f);
    snprintf(out, sizeof out, "%s/notes.txt", tmp);
    CHECK(f.end == FLOW_WELL && said(&f, "Unpacked into") && strcmp(f.made, out) == 0 && strcmp(read_file(out), packed) == 0);
    CHECK(flow_extract_here(&f, &a)); /* a second time: a numbered name, the first left alone */
    drive(&f);
    snprintf(out, sizeof out, "%s/notes (2).txt", tmp);
    CHECK(f.end == FLOW_WELL && strcmp(f.made, out) == 0);
    CHECK(!flow_extract(&f, &a, "/proc/no-such-folder", NULL, NULL, 0) && f.end == FLOW_FAILED && said(&f, "No new file"));
    flow_free(&f);
    archive_free(&a);
}

static void test_extract_here_chooses_the_place(void) {
    struct flow f;
    struct archive a;
    char expect[1024];
    a_folder_for_this_test("here");
    open_it(&f, &a, an_archive("photos.tar.gz", TWO_FILES)); /* two things at the top: a folder named after it */
    CHECK(flow_extract_here(&f, &a));
    drive(&f);
    snprintf(expect, sizeof expect, "%s/photos", tmp);
    CHECK(f.end == FLOW_WELL && strcmp(f.made, expect) == 0);
    CHECK(flow_extract_here(&f, &a));
    drive(&f);
    snprintf(expect, sizeof expect, "%s/photos (2)", tmp);
    CHECK(f.end == FLOW_WELL && strcmp(f.made, expect) == 0 && strstr(the_words(), "photos (2)\n") != NULL);
    open_another(&f, &a, an_archive("one.zip", ZIP "M #mtree\nM ./top type=dir\nM ./top/a type=file size=1\nT top/\nT top/a\nX x top/a\n"));
    CHECK(flow_extract_here(&f, &a));
    drive(&f);
    CHECK(f.end == FLOW_WELL && strcmp(f.made, tmp) == 0); /* one thing at the top: straight beside the archive */
    flow_free(&f);
    archive_free(&a);
}

static void test_an_archive_is_made(void) {
    static const char *const names[] = {"photos", "-odd"};
    struct flow f;
    char out[1024], progress[FLOW_LINE];
    a_folder_for_this_test("pack");
    snprintf(out, sizeof out, "%s/Archive.tar.gz", tmp);
    flow_init(&f, fake, "/bin/cat");
    CHECK(flow_pack(&f, out, tmp, names, 2) && f.stage == FLOW_PACKING);
    flow_progress(&f, progress, sizeof progress);
    CHECK(strstr(progress, "Packing") != NULL);
    drive(&f);
    CHECK(f.end == FLOW_WELL && said(&f, "The archive was made") && said(&f, out) && f.tail.counted == 2);
    CHECK(strcmp(read_file(out), "made\n") == 0);
    CHECK(!flow_pack(&f, out, tmp, names, 0) && f.end == FLOW_FAILED);
    CHECK(flow_pack(&f, "/proc/no-such-folder/x.zip", tmp, names, 1));
    drive(&f);
    CHECK(f.end == FLOW_FAILED && said(&f, "could not be made"));
    flow_progress(&f, progress, sizeof progress);
    CHECK(progress[0] == '\0');
    flow_free(&f);
}

static void test_freeing_a_running_flow_leaves_no_child(void) {
    struct flow f;
    struct archive a;
    a_folder_for_this_test("free");
    flow_init(&f, fake, "/bin/cat");
    archive_init(&a);
    CHECK(flow_open(&f, &a, an_archive("hang.zip", ZIP "M #mtree\nS list\n")));
    CHECK(flow_poll(&f, 50));
    flow_free(&f);
    CHECK(!f.run.running && f.stage == FLOW_IDLE);
    archive_free(&a);
}

int main(int argc, char **argv) {
    if (argc < 2 || realpath(argv[1], fake) == NULL) {
        fprintf(stderr, "usage: flow_test <the stand-in for bsdtar>\n");
        return 2;
    }
    RUN(test_an_archive_opens);
    RUN(test_what_does_not_open);
    RUN(test_everything_is_extracted_and_nothing_written_over);
    RUN(test_only_what_is_selected);
    RUN(test_a_name_that_climbs_out_refuses_it_all);
    RUN(test_a_link_pointing_outside_is_left_out);
    RUN(test_a_bomb_is_asked_about);
    RUN(test_cancelling_removes_nothing);
    RUN(test_a_failed_extraction_says_why);
    RUN(test_a_single_packed_file);
    RUN(test_extract_here_chooses_the_place);
    RUN(test_an_archive_is_made);
    RUN(test_freeing_a_running_flow_leaves_no_child);
    return check_failures != 0;
}
