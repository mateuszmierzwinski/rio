/* file: text read and written whole in the test's own temporary folder; what is not text refused; a failed save leaving the file as it was. */
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "file.h"

static char folder[512];

static const char *in_folder(const char *name) {
    static char path[768];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    return path;
}

static void put(const char *name, const char *bytes, size_t n) {
    FILE *f = fopen(in_folder(name), "wb");
    CHECK(f != NULL && fwrite(bytes, 1, n, f) == n);
    if (f != NULL) {
        fclose(f);
    }
}

/* Whether the file holds exactly these bytes. */
static bool holds(const char *name, const char *bytes, size_t n) {
    char got[256];
    FILE *f = fopen(in_folder(name), "rb");
    size_t have = f != NULL ? fread(got, 1, sizeof got, f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    return f != NULL && have == n && memcmp(got, bytes, n) == 0;
}

static void test_text_is_read_with_its_line_ends(void) {
    struct file_text t = {0};
    put("lf.txt", "one\ntwo\n", 8);
    CHECK(file_read(in_folder("lf.txt"), &t) == FILE_OK && t.n == 8 && t.endings == ENDINGS_LF && memcmp(t.text, "one\ntwo\n", 8) == 0);
    free(t.text);
    put("crlf.txt", "one\r\ntwo\r\n", 10);
    CHECK(file_read(in_folder("crlf.txt"), &t) == FILE_OK && t.n == 8 && t.endings == ENDINGS_CRLF && memcmp(t.text, "one\ntwo\n", 8) == 0);
    free(t.text);
    put("empty.txt", "", 0);
    CHECK(file_read(in_folder("empty.txt"), &t) == FILE_OK && t.n == 0);
    free(t.text);
}

static void test_what_is_not_text_is_refused(void) {
    struct file_text t = {0};
    put("binary", "ab\0cd", 5);
    put("latin1.txt", "caf\xe9\n", 5);
    CHECK(file_read(in_folder("binary"), &t) == FILE_BINARY && t.text == NULL);
    CHECK(file_read(in_folder("latin1.txt"), &t) == FILE_NOT_UTF8 && t.text == NULL);
    CHECK(file_read(in_folder("no-such-file"), &t) == FILE_MISSING);
    CHECK(file_read(folder, &t) == FILE_NOT_PLAIN);
    CHECK(file_said(FILE_NOT_UTF8)[0] != '\0' && file_said(FILE_TOO_LARGE)[0] != '\0' && file_said(FILE_OK)[0] == '\0');
    CHECK(file_said(FILE_RESULTS)[0] == '\0'); /* no result: nothing said, nothing read past the table */
}

static void test_too_large_a_file_is_refused(void) {
    struct file_text t = {0};
    FILE *f = fopen(in_folder("large.txt"), "wb");
    CHECK(f != NULL && fseek(f, (long)FILE_BYTES_MAX, SEEK_SET) == 0 && fputc('x', f) == 'x'); /* one byte past the limit */
    if (f != NULL) {
        fclose(f);
    }
    CHECK(file_read(in_folder("large.txt"), &t) == FILE_TOO_LARGE && t.text == NULL);
}

static void test_a_file_is_written_whole(void) {
    put("save.txt", "old text\n", 9);
    CHECK(chmod(in_folder("save.txt"), 0600) == 0);
    CHECK(file_write(in_folder("save.txt"), "new\ntext\n", 9, ENDINGS_LF) == FILE_OK && holds("save.txt", "new\ntext\n", 9));
    struct stat st;
    CHECK(stat(in_folder("save.txt"), &st) == 0 && (st.st_mode & 0777) == 0600); /* its rights are kept */
    CHECK(file_write(in_folder("save.txt"), "new\ntext\n", 9, ENDINGS_CRLF) == FILE_OK && holds("save.txt", "new\r\ntext\r\n", 11));
    CHECK(file_write(in_folder("fresh.txt"), "", 0, ENDINGS_LF) == FILE_OK && holds("fresh.txt", "", 0)); /* a new file, and an empty one */
    CHECK(access(in_folder(".save.txt.1.rio-edit"), F_OK) != 0);
}

static void test_a_link_stays_a_link(void) {
    struct stat st;
    char target[768];
    put("target.txt", "old", 3);
    snprintf(target, sizeof target, "%s", in_folder("target.txt"));
    CHECK(symlink(target, in_folder("link.txt")) == 0);
    CHECK(file_write(in_folder("link.txt"), "new", 3, ENDINGS_LF) == FILE_OK && holds("target.txt", "new", 3));
    CHECK(lstat(in_folder("link.txt"), &st) == 0 && S_ISLNK(st.st_mode));
}

/* A save that cannot be made leaves the file there was, and no temporary file behind. */
static void test_a_failed_save_changes_nothing(void) {
    char temporary[64];
    put("kept.txt", "kept", 4);
    CHECK(mkdir(in_folder("is-a-folder"), 0755) == 0);
    CHECK(file_write(in_folder("is-a-folder"), "x", 1, ENDINGS_LF) == FILE_FAILED); /* a folder cannot be renamed over */
    snprintf(temporary, sizeof temporary, ".is-a-folder.%u.rio-edit", (unsigned)getpid());
    CHECK(access(in_folder(temporary), F_OK) != 0);
    CHECK(file_write(in_folder("no-such-folder/file.txt"), "x", 1, ENDINGS_LF) == FILE_FAILED);
    CHECK(holds("kept.txt", "kept", 4));
}

int main(void) {
    const char *tmp = getenv("TEST_TMPDIR");
    snprintf(folder, sizeof folder, "%s/rio-edit-file-test.%u", tmp != NULL ? tmp : "/tmp", (unsigned)getpid());
    if (mkdir(folder, 0700) != 0) {
        perror(folder);
        return 1;
    }
    test_text_is_read_with_its_line_ends();
    test_what_is_not_text_is_refused();
    test_too_large_a_file_is_refused();
    test_a_file_is_written_whole();
    test_a_link_stays_a_link();
    test_a_failed_save_changes_nothing();
    return CHECKS_DONE();
}
