/* Files' pure part (src/files.h): order, paths, the grid, history, sizes,
 * and names a hostile disk could hold. */
#include "files.h"
#include "shortcut_form.h"

#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void test_folders_first_then_names(void) {
    static struct files_list l;
    const char *names[] = {"zeta.txt", "Alpha", "beta", "apple"};
    const bool dirs[] = {false, true, false, true};
    for (uint32_t i = 0; i < 4; i++) {
        snprintf(l.e[i].name, FILES_NAME, "%s", names[i]);
        l.e[i].dir = dirs[i];
    }
    l.n = 4;
    files_sort(&l);
    CHECK(strcmp(l.e[0].name, "Alpha") == 0 && strcmp(l.e[1].name, "apple") == 0);
    CHECK(strcmp(l.e[2].name, "beta") == 0 && strcmp(l.e[3].name, "zeta.txt") == 0);
}

static void test_paths(void) {
    char out[FILES_PATH], longname[FILES_PATH + 8];
    CHECK(files_join("/", "etc", out) && strcmp(out, "/etc") == 0);
    CHECK(files_join("/usr/lib/", "rio", out) && strcmp(out, "/usr/lib/rio") == 0);
    CHECK(!files_join("/etc", "..", out) && out[0] == '\0' && !files_join("/etc", ".", out));
    CHECK(!files_join("/etc", "a/b", out) && !files_join("/etc", "", out) && !files_join("etc", "x", out));
    memset(longname, 'n', sizeof longname - 1), longname[sizeof longname - 1] = '\0';
    CHECK(!files_join("/", longname, out)); /* would not fit: refused, not cut */
    files_parent("/usr/lib/rio", out);
    CHECK(strcmp(out, "/usr/lib") == 0);
    files_parent("/usr/", out);
    CHECK(strcmp(out, "/") == 0);
    files_parent("/", out);
    CHECK(strcmp(out, "/") == 0);
    files_parent("relative/x", out);
    CHECK(strcmp(out, "/") == 0);
}

static void test_the_grid(void) {
    struct files_grid g = {.x = 160, .y = 70, .w = 400, .h = 200, .cell_w = 100, .cell_h = 90};
    int32_t x, y;
    CHECK(files_columns(&g) == 4);
    files_cell(&g, 5, &x, &y);
    CHECK(x == 260 && y == 160);
    CHECK(files_entry_at(&g, 10, 265, 165) == 5 && files_entry_at(&g, 10, 165, 75) == 0);
    CHECK(files_entry_at(&g, 5, 265, 165) == -1);  /* past the last entry */
    CHECK(files_entry_at(&g, 10, 100, 100) == -1); /* left of the grid: the sidebar */
    CHECK(files_scroll_max(&g, 10) == 70 && files_scroll_max(&g, 8) == 0); /* 3 rows of 90 in 200 */
    g.scroll = files_scroll_clamp(&g, 10, 500);
    CHECK(g.scroll == 70 && files_entry_at(&g, 10, 165, 75) == 0 && files_entry_at(&g, 10, 165, 95) == 4);
    CHECK(files_scroll_clamp(&g, 10, -5) == 0);
    g.cell_w = 0;
    CHECK(files_columns(&g) == 1 && files_entry_at(&g, 10, 165, 75) == -1); /* a grid with no cell: nothing, no division */
}

static void test_history(void) {
    static struct files_history h;
    char name[16];
    CHECK(files_back(&h) == NULL && files_forward(&h) == NULL);
    files_visit(&h, "/"), files_visit(&h, "/etc"), files_visit(&h, "/etc/rio");
    CHECK(strcmp(files_back(&h), "/etc") == 0 && strcmp(files_back(&h), "/") == 0 && files_back(&h) == NULL);
    CHECK(strcmp(files_forward(&h), "/etc") == 0);
    files_visit(&h, "/usr"); /* somewhere new: /etc/rio is forgotten */
    CHECK(files_forward(&h) == NULL && strcmp(files_back(&h), "/etc") == 0);
    for (int i = 0; i < 40; i++) { /* more than it keeps: the oldest go, none is lost track of */
        snprintf(name, sizeof name, "/d%d", i);
        files_visit(&h, name);
    }
    CHECK(h.n == FILES_HISTORY && h.at == FILES_HISTORY - 1u && strcmp(h.path[h.at], "/d39") == 0);
    CHECK(strcmp(files_back(&h), "/d38") == 0);
}

static void test_sizes(void) {
    char out[FILES_SIZE_TEXT];
    files_size_text(0, out);
    CHECK(strcmp(out, "0 B") == 0);
    files_size_text(1536, out);
    CHECK(strcmp(out, "1.5 KB") == 0);
    files_size_text(12u << 20, out);
    CHECK(strcmp(out, "12 MB") == 0);
    files_size_text(~0ull, out);
    CHECK(strlen(out) < FILES_SIZE_TEXT && strstr(out, "TB") != NULL);
}

/* Choosing for another program: the modes' words, the name typed, and what
 * is given back; nothing for a name that is no name. */
static void test_choosing(void) {
    char name[FILES_NAME] = "a", out[FILES_PATH];
    CHECK(files_choose_of("open") == CHOOSE_OPEN && files_choose_of("save") == CHOOSE_SAVE);
    CHECK(files_choose_of("folder") == CHOOSE_FOLDER && files_choose_of("") == CHOOSE_NOTHING);
    CHECK(files_choose_of("delete") == CHOOSE_NOTHING);
    CHECK(files_name_key(name, 'b') && strcmp(name, "ab") == 0);
    CHECK(files_name_key(name, '/') && strcmp(name, "ab") == 0); /* taken, not added */
    CHECK(!files_name_key(name, 0xff0du) && strcmp(name, "ab") == 0);
    CHECK(files_name_key(name, 0xff08u) && files_name_key(name, 0xff08u) && name[0] == '\0');
    CHECK(files_name_key(name, 0xff08u) && name[0] == '\0'); /* nothing left to take */
    for (uint32_t i = 0; i < 2u * FILES_NAME; i++) {
        (void)files_name_key(name, 'x');
    }
    CHECK(strlen(name) == FILES_NAME - 1u);
    CHECK(files_choice(CHOOSE_FOLDER, "/root", "", out) && strcmp(out, "/root") == 0);
    CHECK(files_choice(CHOOSE_SAVE, "/root", "page.html", out) && strcmp(out, "/root/page.html") == 0);
    CHECK(files_choice(CHOOSE_OPEN, "/", "f", out) && strcmp(out, "/f") == 0);
    CHECK(!files_choice(CHOOSE_SAVE, "/root", "", out) && out[0] == '\0');
    CHECK(!files_choice(CHOOSE_SAVE, "/root", "..", out) && !files_choice(CHOOSE_NOTHING, "/root", "f", out));
}

static void test_names_for_new_things(void) {
    char out[FILES_NAME];
    files_free_name("New folder", 0, out);
    CHECK(strcmp(out, "New folder") == 0);
    files_free_name("New folder", 1, out);
    CHECK(strcmp(out, "New folder 2") == 0);
    files_free_name("notes.txt", 2, out);
    CHECK(strcmp(out, "notes 3.txt") == 0);
    files_free_name(".profile", 1, out); /* a leading dot is the name, not an ending */
    CHECK(strcmp(out, ".profile 2") == 0);
    CHECK(strcmp(files_leaf("/root/a.txt"), "a.txt") == 0 && strcmp(files_leaf("/"), "/") == 0);
    CHECK(strcmp(files_leaf("plain"), "plain") == 0);
}

static void test_a_copied_path_goes_through_the_clipboard(void) {
    char text[FILES_CLIP], path[FILES_PATH];
    CHECK(files_clip_text("/volumes/STICK/My file.txt", text) && strcmp(text, "file:///volumes/STICK/My file.txt\n") == 0);
    CHECK(files_clip_path(text, path) && strcmp(path, "/volumes/STICK/My file.txt") == 0);
    CHECK(!files_clip_text("relative", text) && !files_clip_text("/a\nb", text));
    CHECK(!files_clip_path("some words somebody copied", path) && path[0] == '\0');
    CHECK(!files_clip_path("file://host/share", path)); /* another machine's: not a path here */
    CHECK(files_clip_path("file:///a\nfile:///b\n", path) && strcmp(path, "/a") == 0); /* the first of several */
}

static void test_types_and_counts(void) {
    char out[FILES_COUNT_TEXT];
    CHECK(strcmp(files_type("notes.txt", false), "Text file") == 0 && strcmp(files_type("PHOTO.JPG", false), "Picture") == 0);
    CHECK(strcmp(files_opener("film.mp4"), "/usr/bin/rio-vlc") == 0 && strcmp(files_opener("a.mp3"), "/usr/bin/rio-vlc") == 0);
    CHECK(strcmp(files_opener("a.wav"), "/usr/bin/rio-recorder") == 0);
    CHECK(strcmp(files_opener("photo.PNG"), "/usr/bin/rio-pictures") == 0 && files_opener("drawing.gif") == NULL);
    CHECK(files_opener("notes.txt") == NULL && files_opener("mp4") == NULL && files_opener("") == NULL);
    CHECK(strcmp(files_type("film.mkv", false), "Film") == 0 && strcmp(files_type("main.c", false), "Program source") == 0);
    CHECK(strcmp(files_type("data.bin", false), "File") == 0 && strcmp(files_type(".txt", false), "File") == 0);
    CHECK(strcmp(files_type("pictures.png", true), "Folder") == 0); /* a folder, whatever it is called */
    files_count_text(12, false, out);
    CHECK(strcmp(out, "12 objects") == 0);
    files_count_text(1, true, out);
    CHECK(strcmp(out, "1 object, 1 selected") == 0);
    files_count_text(0, false, out);
    CHECK(strcmp(out, "0 objects") == 0);
}

static void test_disks_that_wait_to_be_opened(void) {
    static const char disks[] = "disk nvme0n1 nvme 128035676160 512 gpt system TS128GMTE110S\n"
                                "part nvme0n1p3 nvme0n1 135268352 114800640 xfs - - SPARE\n"
                                "disk sda usb 64023257088 512 dos removable SABRENT\n"
                                "part sda1 sda 2048 262144 vfat - - boot\n"
                                "part sda2 sda 264192 7116800 unknown - - -\n"
                                "disk sdb usb 30979129856 512 dos removable Memorex USB Flash Drive\n"
                                "part sdb1 sdb 2048 30251008 vfat mounted /volumes/FATSTICK FATSTICK\n"
                                "part sdb2 sdb 30253056 30253056 xfs - - -\n";
    struct files_waiting w[FILES_WAITING];
    char at[FILES_PATH];
    CHECK(files_waiting_disks(disks, w) == 3u); /* not the fixed disk's, not the unknown one */
    CHECK(strcmp(w[0].volume, "sda1") == 0 && strcmp(w[0].shown, "boot") == 0 && !w[0].mounted);
    CHECK(strcmp(w[1].volume, "sdb1") == 0 && strcmp(w[1].shown, "FATSTICK") == 0 && w[1].mounted); /* by its folder's name */
    CHECK(strcmp(w[2].volume, "sdb2") == 0 && strcmp(w[2].shown, "sdb2") == 0 && !w[2].mounted); /* no label: its name */
    CHECK(files_mounted_at(disks, "sdb1", at) && strcmp(at, "/volumes/FATSTICK") == 0);
    CHECK(!files_mounted_at(disks, "sda1", at) && !files_mounted_at(disks, "sdz9", at));
    CHECK(files_waiting_disks("", w) == 0u);
}

/* What opens a file is told from what it holds; its name is asked only when the content says nothing. */
static void test_the_content_chooses_the_program(void) {
    struct files_opening o = files_opening_of(FILEKIND_MP4, "notes.txt");
    CHECK(o.how == FILES_OPEN_WITH && strcmp(o.program, "/usr/bin/rio-vlc") == 0); /* a film called a text */
    o = files_opening_of(FILEKIND_TEXT_UTF8, "film.mp4");
    CHECK(o.how == FILES_OPEN_AS_TEXT && o.program == NULL); /* a text called a film */
    o = files_opening_of(FILEKIND_WAV, "a.bin");
    CHECK(o.how == FILES_OPEN_WITH && strcmp(o.program, "/usr/bin/rio-recorder") == 0);
    o = files_opening_of(FILEKIND_JPEG, "a");
    CHECK(o.how == FILES_OPEN_WITH && strcmp(o.program, "/usr/bin/rio-pictures") == 0);
    CHECK(files_opening_of(FILEKIND_GIF, "a.gif").how == FILES_OPEN_NOTHING); /* the viewer does not decode it */
    CHECK(files_opening_of(FILEKIND_FLAC, "a").how == FILES_OPEN_WITH && files_opening_of(FILEKIND_MIDI, "a.mid").how == FILES_OPEN_NOTHING);
    CHECK(files_opening_of(FILEKIND_EMPTY, "new.txt").how == FILES_OPEN_AS_TEXT && files_opening_of(FILEKIND_SVG, "a.svg").how == FILES_OPEN_AS_TEXT);
    CHECK(files_opening_of(FILEKIND_JSON, "a").how == FILES_OPEN_AS_TEXT);
    o = files_opening_of(FILEKIND_ZIP, "photos.txt"); /* an archive whatever it is called */
    CHECK(o.how == FILES_OPEN_WITH && strcmp(o.program, FILES_ARCHIVES) == 0);
    o = files_opening_of(FILEKIND_UNKNOWN, "old.tar.lzma"); /* lzma's bytes do not say: its name does */
    CHECK(o.how == FILES_OPEN_WITH && strcmp(o.program, FILES_ARCHIVES) == 0);
    CHECK(files_is_archive(FILEKIND_7Z, "a") && files_is_archive(FILEKIND_TAR, "a") && files_is_archive(FILEKIND_XZ, "a.bin"));
    CHECK(files_is_archive(FILEKIND_UNKNOWN, "a.lzma") && !files_is_archive(FILEKIND_UNKNOWN, "a.bin"));
    CHECK(!files_is_archive(FILEKIND_PNG, "a.zip") && !files_is_archive(FILEKIND_TEXT_UTF8, "notes"));
    CHECK(strcmp(files_compress_kind(0), "zip") == 0 && strcmp(files_compress_kind(1), "7z") == 0);
    CHECK(strcmp(files_compress_kind(FILES_COMPRESS_KINDS - 1u), "tar") == 0 && files_compress_kind(FILES_COMPRESS_KINDS) == NULL);
}

/* Opening never runs anything, whatever the file is called; and a name is believed only when the content says nothing. */
static void test_opening_never_runs_a_file(void) {
    struct files_opening o = files_opening_of(FILEKIND_SCRIPT_SHELL, "holiday.png");
    CHECK(o.how == FILES_OPEN_AS_TEXT && o.program == NULL); /* a script called a picture is shown as text */
    CHECK(files_opening_of(FILEKIND_ELF_RISCV64, "film.mp4").how == FILES_OPEN_NOTHING); /* a program called a film */
    CHECK(files_opening_of(FILEKIND_ICO, "a.ico").how == FILES_OPEN_NOTHING && files_opening_of(FILEKIND_PDF, "a.pdf").how == FILES_OPEN_NOTHING);
    o = files_opening_of(FILEKIND_UNKNOWN, "cut.mp4");
    CHECK(o.how == FILES_OPEN_WITH && strcmp(o.program, "/usr/bin/rio-vlc") == 0); /* the name, when the content says nothing */
    CHECK(files_opening_of(FILEKIND_UNKNOWN, "data.bin").how == FILES_OPEN_NOTHING && files_opening_of(FILEKIND_UNKNOWN, "x.txt").how == FILES_OPEN_NOTHING);
}

/* A shortcut's Details: keys go to the field typed into, Tab and the arrows
 * change it, and it can be saved once it has a name and a program's full path. */
static void test_a_shortcuts_form_is_typed_into(void) {
    struct shortcut_form form;
    uint32_t room = 0;
    char file[16];
    memset(&form, 0, sizeof form);
    CHECK(!shortcut_form_ready(&form) && shortcut_form_key(&form, 'A') && shortcut_form_key(&form, 'b'));
    CHECK(strcmp(form.s.name, "Ab") == 0 && shortcut_form_key(&form, 0xff08u) && strcmp(form.s.name, "A") == 0);
    CHECK(shortcut_form_key(&form, 0xff09u) && form.field == FORM_TARGET && shortcut_form_key(&form, 'x') && !shortcut_form_ready(&form));
    CHECK(shortcut_form_key(&form, 0xff08u) && shortcut_form_key(&form, 0xff08u) && form.s.target[0] == '\0'); /* nothing left to take: nothing happens */
    CHECK(shortcut_form_key(&form, '/') && !shortcut_form_ready(&form) && shortcut_form_key(&form, 'p') && shortcut_form_ready(&form));
    CHECK(shortcut_form_key(&form, 0xff52u) && form.field == FORM_NAME && shortcut_form_key(&form, 0xff52u) && form.field == FORM_ICON);
    CHECK(shortcut_form_key(&form, 0xff54u) && form.field == FORM_NAME && !shortcut_form_key(&form, 0xffe1u)); /* Shift is nobody's */
    form.field = FORM_ICON;
    for (uint32_t i = 0; i < 2u * SHORTCUT_ICON; i++) {
        CHECK(shortcut_form_key(&form, 'i'));
    }
    CHECK(strlen(form.s.icon) == SHORTCUT_ICON - 1u); /* never past its room */
    CHECK(strcmp(shortcut_form_label(FORM_TARGET), "Program") == 0 && shortcut_form_label(9)[0] == '\0');
    CHECK(shortcut_form_value(&form, FORM_ARGUMENTS, &room) == form.s.arguments && room == SHORTCUT_ARGUMENTS);
    CHECK(shortcut_form_value(&form, FORM_FIELDS, &room) == NULL);
    CHECK(shortcut_form_file_name("Paint", file, sizeof file) && strcmp(file, "Paint.lnk") == 0);
    CHECK(shortcut_form_file_name("Paint.LNK", file, sizeof file) && strcmp(file, "Paint.LNK") == 0);
    CHECK(!shortcut_form_file_name("", file, sizeof file) && !shortcut_form_file_name("A name that is too long", file, sizeof file));
}

int main(void) {
    test_a_shortcuts_form_is_typed_into();
    test_the_content_chooses_the_program();
    test_opening_never_runs_a_file();
    test_disks_that_wait_to_be_opened();
    test_choosing();
    test_folders_first_then_names();
    test_paths();
    test_the_grid();
    test_history();
    test_sizes();
    test_names_for_new_things();
    test_types_and_counts();
    test_a_copied_path_goes_through_the_clipboard();
    return failures != 0;
}
