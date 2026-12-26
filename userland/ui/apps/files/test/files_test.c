/* Files' pure part (src/files.h): order, paths, the grid, history, sizes,
 * and names a hostile disk could hold. */
#include "files.h"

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

int main(void) {
    test_choosing();
    test_folders_first_then_names();
    test_paths();
    test_the_grid();
    test_history();
    test_sizes();
    return failures != 0;
}
