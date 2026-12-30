#include <string.h>

#include "check.h"
#include "outname.h"

static void test_absolute(void) {
    char out[32];
    CHECK(out_absolute("/home/matt", "a.zip", out, sizeof out) && strcmp(out, "/home/matt/a.zip") == 0);
    CHECK(out_absolute("/", "a.zip", out, sizeof out) && strcmp(out, "/a.zip") == 0);
    CHECK(out_absolute("/anywhere", "/x/a.zip", out, sizeof out) && strcmp(out, "/x/a.zip") == 0);
    CHECK(out_absolute(NULL, "/x", out, sizeof out));
    CHECK(!out_absolute("", "a.zip", out, sizeof out) && !out_absolute(NULL, "a.zip", out, sizeof out));
    CHECK(!out_absolute("relative", "a.zip", out, sizeof out));
    CHECK(!out_absolute("/home", "", out, sizeof out) && !out_absolute("/home", NULL, out, sizeof out));
    CHECK(!out_absolute("/a/long/folder/of/many/letters", "and-a-long-name.zip", out, sizeof out));
}

static void test_split(void) {
    char folder[32], name[16];
    CHECK(out_split("/a/b/c.zip", folder, sizeof folder, name, sizeof name) && strcmp(folder, "/a/b") == 0 && strcmp(name, "c.zip") == 0);
    CHECK(out_split("/c", folder, sizeof folder, name, sizeof name) && strcmp(folder, "/") == 0 && strcmp(name, "c") == 0);
    CHECK(out_split("/a/dir///", folder, sizeof folder, name, sizeof name) && strcmp(folder, "/a") == 0 && strcmp(name, "dir") == 0);
    CHECK(out_split("/a//b", folder, sizeof folder, name, sizeof name) && strcmp(folder, "/a") == 0 && strcmp(name, "b") == 0);
    CHECK(!out_split("/", folder, sizeof folder, name, sizeof name));
    CHECK(!out_split("", folder, sizeof folder, name, sizeof name) && !out_split(NULL, folder, sizeof folder, name, sizeof name));
    CHECK(!out_split("relative/x", folder, sizeof folder, name, sizeof name));
    CHECK(!out_split("/a/..", folder, sizeof folder, name, sizeof name) && !out_split("/a/.", folder, sizeof folder, name, sizeof name));
    CHECK(!out_split("/a/a-name-too-long-for-it", folder, sizeof folder, name, sizeof name));
    CHECK(!out_split("/a/b", folder, 2, name, sizeof name));
}

static void test_stems(void) {
    char out[32];
    CHECK(out_stem("photos.tar.gz", out, sizeof out) && strcmp(out, "photos") == 0);
    CHECK(out_stem("a.b.zip", out, sizeof out) && strcmp(out, "a.b") == 0);
    CHECK(out_stem("x.TGZ", out, sizeof out) && strcmp(out, "x") == 0);
    CHECK(out_stem("plain", out, sizeof out) && strcmp(out, "plain") == 0);
    CHECK(out_stem(".zip", out, sizeof out) && strcmp(out, ".zip") == 0);
    CHECK(!out_stem("a-name-longer-than-the-room.zip", out, 8));
}

static void test_unpacked_names(void) {
    char out[32];
    CHECK(out_unpacked("notes.txt.gz", out, sizeof out) && strcmp(out, "notes.txt") == 0);
    CHECK(out_unpacked("disk.img.xz", out, sizeof out) && strcmp(out, "disk.img") == 0);
    CHECK(out_unpacked("blob", out, sizeof out) && strcmp(out, "blob.out") == 0);
    CHECK(out_unpacked("a.zip", out, sizeof out) && strcmp(out, "a.zip.out") == 0);
    CHECK(!out_unpacked("a-name-longer-than-the-room.gz", out, 8));
}

static void test_parts_and_numbers(void) {
    char stem[16], suffix[8], out[40];
    CHECK(out_part("notes.txt", stem, sizeof stem, suffix, sizeof suffix) && strcmp(stem, "notes") == 0 && strcmp(suffix, ".txt") == 0);
    CHECK(out_part("photos", stem, sizeof stem, suffix, sizeof suffix) && strcmp(stem, "photos") == 0 && suffix[0] == '\0');
    CHECK(out_part(".profile", stem, sizeof stem, suffix, sizeof suffix) && strcmp(stem, ".profile") == 0 && suffix[0] == '\0');
    CHECK(!out_part("x.a-long-suffix", stem, sizeof stem, suffix, sizeof suffix));
    CHECK(out_numbered("/home", "photos", "", 1, out, sizeof out) && strcmp(out, "/home/photos") == 0);
    CHECK(out_numbered("/home", "photos", "", 2, out, sizeof out) && strcmp(out, "/home/photos (2)") == 0);
    CHECK(out_numbered("/", "notes", ".txt", 3, out, sizeof out) && strcmp(out, "/notes (3).txt") == 0);
    CHECK(out_numbered("/home", "Archive", ".tar.gz", OUT_NUMBER_MAX, out, sizeof out) && strcmp(out, "/home/Archive (999).tar.gz") == 0);
    CHECK(!out_numbered("/home", "photos", "", 0, out, sizeof out));
    CHECK(!out_numbered("/home", "photos", "", OUT_NUMBER_MAX + 1u, out, sizeof out));
    CHECK(!out_numbered("/home", "", ".zip", 1, out, sizeof out));
    CHECK(!out_numbered("/home", "photos", "", 2, out, 14));
}

static void test_one_folder_for_all(void) {
    static const char *const same[] = {"/home/a", "/home/b/", "/home/c.txt"}, *const other[] = {"/home/a", "/tmp/b"};
    static const char *const nested[] = {"/home/a", "/home/a/b"}, *const bad[] = {"/home/a", "relative"};
    char folder[32];
    CHECK(out_same_folder(same, 3, folder, sizeof folder) && strcmp(folder, "/home") == 0);
    CHECK(out_same_folder(same, 1, folder, sizeof folder));
    CHECK(!out_same_folder(other, 2, folder, sizeof folder));
    CHECK(!out_same_folder(nested, 2, folder, sizeof folder));
    CHECK(!out_same_folder(bad, 2, folder, sizeof folder));
    CHECK(!out_same_folder(same, 0, folder, sizeof folder));
}

int main(void) {
    RUN(test_absolute);
    RUN(test_split);
    RUN(test_stems);
    RUN(test_unpacked_names);
    RUN(test_parts_and_numbers);
    RUN(test_one_folder_for_all);
    return check_failures != 0;
}
