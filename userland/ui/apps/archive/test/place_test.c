#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "kind.h"
#include "place.h"

static char tmp[512];

static void a_folder_for_this_test(const char *name) {
    snprintf(tmp, sizeof tmp, "%s/place-%s-%d", getenv("TEST_TMPDIR") != NULL ? getenv("TEST_TMPDIR") : "/tmp", name, (int)getpid());
    CHECK(mkdir(tmp, 0755) == 0);
}

static void write_file(const char *name, const char *bytes, size_t n) {
    char path[1024];
    FILE *file;
    snprintf(path, sizeof path, "%s/%s", tmp, name);
    file = fopen(path, "wb");
    CHECK(file != NULL && fwrite(bytes, 1, n, file) == n);
    if (file != NULL) {
        fclose(file);
    }
}

static void test_a_files_head(void) {
    char path[1024];
    uint8_t head[KIND_HEAD];
    size_t have = 99;
    uint64_t size = 99;
    a_folder_for_this_test("head");
    write_file("a.zip", "PK\x03\x04tail", 8);
    write_file("empty", "", 0);
    snprintf(path, sizeof path, "%s/a.zip", tmp);
    CHECK(place_head(path, head, sizeof head, &have, &size) && have == 8 && size == 8 && memcmp(head, "PK\x03\x04", 4) == 0);
    CHECK(place_head(path, head, 3, &have, &size) && have == 3 && size == 8);
    snprintf(path, sizeof path, "%s/empty", tmp);
    CHECK(place_head(path, head, sizeof head, &have, &size) && have == 0 && size == 0);
}

static void test_what_has_no_head(void) {
    char path[1024];
    uint8_t head[KIND_HEAD];
    size_t have;
    uint64_t size;
    a_folder_for_this_test("nohead");
    snprintf(path, sizeof path, "%s/missing", tmp);
    CHECK(!place_head(path, head, sizeof head, &have, &size));
    CHECK(!place_head(tmp, head, sizeof head, &have, &size)); /* a folder */
    snprintf(path, sizeof path, "%s/fifo", tmp);
    CHECK(mkfifo(path, 0600) == 0);
    CHECK(!place_head(path, head, sizeof head, &have, &size)); /* and it does not wait for a writer */
}

static void test_free_room_and_folders(void) {
    char path[1024];
    a_folder_for_this_test("room");
    CHECK(place_free_bytes(tmp) > 0 && place_free_bytes(tmp) != UINT64_MAX);
    snprintf(path, sizeof path, "%s/missing", tmp);
    CHECK(place_free_bytes(path) == UINT64_MAX);
    CHECK(place_is_folder(tmp) && !place_is_folder(path));
    write_file("file", "x", 1);
    snprintf(path, sizeof path, "%s/file", tmp);
    CHECK(!place_is_folder(path));
}

static void test_new_folders_never_take_a_name(void) {
    char made[1024], expect[1024];
    a_folder_for_this_test("folders");
    write_file("photos (2)", "a file in the way", 17);
    CHECK(place_new_folder(tmp, "photos", made, sizeof made));
    snprintf(expect, sizeof expect, "%s/photos", tmp);
    CHECK(strcmp(made, expect) == 0 && place_is_folder(made));
    CHECK(place_new_folder(tmp, "photos", made, sizeof made));
    snprintf(expect, sizeof expect, "%s/photos (3)", tmp);
    CHECK(strcmp(made, expect) == 0 && place_is_folder(made));
    CHECK(!place_new_folder("/proc/no-such-folder", "photos", made, sizeof made));
    CHECK(!place_new_folder(tmp, "", made, sizeof made));
    CHECK(!place_new_folder(tmp, "photos", made, 8));
}

static void test_new_files_never_take_a_name(void) {
    char made[1024], expect[1024], link[1024];
    int fd;
    a_folder_for_this_test("files");
    write_file("notes.txt", "mine", 4);
    snprintf(link, sizeof link, "%s/notes (2).txt", tmp);
    CHECK(symlink("/etc/passwd", link) == 0); /* a link in the way is taken, and never followed */
    fd = place_new_file(tmp, "notes.txt", made, sizeof made);
    snprintf(expect, sizeof expect, "%s/notes (3).txt", tmp);
    CHECK(fd >= 0 && strcmp(made, expect) == 0);
    if (fd >= 0) {
        close(fd);
    }
    CHECK(place_new_file("/proc/no-such-folder", "notes.txt", made, sizeof made) < 0);
    CHECK(place_new_file(tmp, "", made, sizeof made) < 0);
}

static void test_free_paths(void) {
    char out[1024], expect[1024];
    a_folder_for_this_test("paths");
    CHECK(place_free_path(tmp, "Archive", ".zip", out, sizeof out));
    snprintf(expect, sizeof expect, "%s/Archive.zip", tmp);
    CHECK(strcmp(out, expect) == 0 && access(out, F_OK) != 0); /* nothing is made */
    write_file("Archive.zip", "x", 1);
    CHECK(place_free_path(tmp, "Archive", ".zip", out, sizeof out));
    snprintf(expect, sizeof expect, "%s/Archive (2).zip", tmp);
    CHECK(strcmp(out, expect) == 0);
    CHECK(!place_free_path(tmp, "Archive", ".zip", out, 10));
}

static void test_what_is_there_already(void) {
    struct entries list;
    static const char *const only[] = {"dir"};
    const struct entry_fields a = {.name = "a.txt"}, b = {.name = "dir/b.txt"}, c = {.name = "dir/c.txt"}, d = {.name = "dir", .type = ENTRY_DIR};
    char path[1024];
    a_folder_for_this_test("taken");
    entries_init(&list);
    (void)entries_add(&list, &a), (void)entries_add(&list, &d), (void)entries_add(&list, &b), (void)entries_add(&list, &c);
    CHECK(place_taken(&list, tmp, NULL, 0) == 0);
    write_file("a.txt", "x", 1);
    snprintf(path, sizeof path, "%s/dir", tmp);
    CHECK(mkdir(path, 0755) == 0);
    write_file("dir/b.txt", "x", 1);
    CHECK(place_taken(&list, tmp, NULL, 0) == 2); /* the folder itself is not counted */
    CHECK(place_taken(&list, tmp, only, 1) == 1);
    CHECK(place_taken(&list, "/proc/no-such-folder", NULL, 0) == 0);
    entries_free(&list);
}

int main(void) {
    RUN(test_a_files_head);
    RUN(test_what_has_no_head);
    RUN(test_free_room_and_folders);
    RUN(test_new_folders_never_take_a_name);
    RUN(test_new_files_never_take_a_name);
    RUN(test_free_paths);
    RUN(test_what_is_there_already);
    return check_failures != 0;
}
