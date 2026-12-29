/* deskgrid: where icons stand, moved, packed and remembered. */
#include "check.h"
#include "deskgrid.h"

#include <string.h>

static struct deskgrid g;
static const char *const five[] = {"ROOT", "BOOT", "Disks", "Home", "Trash"};

static bool at(const char *key, int32_t col, int32_t row) {
    int32_t c = -1, r = -1;
    return deskgrid_cell(&g, key, &c, &r) && c == col && r == row;
}

static void fresh(void) {
    memset(&g, 0, sizeof g);
    deskgrid_size(&g, 3, 4);
    deskgrid_set(&g, five, 5);
}

static void test_new_icons_go_down_the_first_column_then_the_next(void) {
    fresh();
    CHECK(at("ROOT", 0, 0) && at("BOOT", 0, 1) && at("Disks", 0, 2) && at("Home", 0, 3) && at("Trash", 1, 0));
    CHECK(!at("nothing", 0, 0));
}

static void test_an_icon_moves_and_keeps_its_place(void) {
    const char *const with_stick[] = {"ROOT", "BOOT", "Disks", "Home", "Trash", "vol:STICK"};
    fresh();
    CHECK(deskgrid_move(&g, "Trash", 2, 3) && at("Trash", 2, 3));
    CHECK(!deskgrid_move(&g, "Trash", 2, 3));                        /* where it is */
    CHECK(deskgrid_move(&g, "Home", 0, 0) && !at("Home", 0, 0));     /* ROOT stands there: the nearest free one */
    CHECK(deskgrid_move(&g, "Home", 99, -5) && at("Home", 2, 0));    /* outside: the nearest cell inside */
    CHECK(!deskgrid_move(&g, "nothing", 0, 0));
    deskgrid_set(&g, with_stick, 6);
    CHECK(at("vol:STICK", 0, 3) && at("Trash", 2, 3));               /* the first free cell; the others stay */
    CHECK(deskgrid_move(&g, "vol:STICK", 1, 2));
    deskgrid_set(&g, five, 5);                                       /* pulled out */
    CHECK(!at("vol:STICK", 1, 2));
    deskgrid_set(&g, with_stick, 6);                                 /* and back: where it was */
    CHECK(at("vol:STICK", 1, 2));
}

/* A new icon whose key comes earlier in the list does not take the cell of
 * one that was there (a folder made on the desktop pushed a file aside). */
static void test_a_new_icon_takes_no_ones_cell(void) {
    const char *const before[] = {"ROOT", "file:Work", "file:hello.txt"};
    const char *const after[] = {"ROOT", "file:New folder", "file:Work", "file:hello.txt"};
    memset(&g, 0, sizeof g);
    deskgrid_size(&g, 3, 4);
    deskgrid_set(&g, before, 3);
    CHECK(at("file:Work", 0, 1) && at("file:hello.txt", 0, 2));
    deskgrid_set(&g, after, 4);
    CHECK(at("file:Work", 0, 1) && at("file:hello.txt", 0, 2) && at("file:New folder", 0, 3));
}

static void test_packing_keeps_an_order(void) {
    const char *standing[8];
    const char *const sorted[] = {"BOOT", "Disks", "Home", "ROOT", "Trash"};
    fresh();
    (void)deskgrid_move(&g, "ROOT", 2, 2);
    (void)deskgrid_move(&g, "Disks", 1, 3);
    CHECK(deskgrid_standing(&g, standing, 8) == 5 && strcmp(standing[0], "BOOT") == 0 && strcmp(standing[4], "ROOT") == 0);
    deskgrid_pack(&g, standing, 5); /* aligned: the same order, no gaps */
    CHECK(at("BOOT", 0, 0) && at("Home", 0, 1) && at("Trash", 0, 2) && at("Disks", 0, 3) && at("ROOT", 1, 0));
    deskgrid_pack(&g, sorted, 5);
    CHECK(at("BOOT", 0, 0) && at("Disks", 0, 1) && at("Home", 0, 2) && at("ROOT", 0, 3) && at("Trash", 1, 0));
    deskgrid_pack(&g, sorted, 3); /* an order that leaves two out: they follow */
    CHECK(at("Home", 0, 2) && at("ROOT", 0, 3) && at("Trash", 1, 0));
}

static void test_a_smaller_screen_brings_them_in(void) {
    fresh();
    (void)deskgrid_move(&g, "Trash", 2, 3);
    deskgrid_size(&g, 2, 3);
    CHECK(at("ROOT", 0, 0) && !at("Trash", 2, 3) && !at("Home", 0, 3));
    CHECK(at("Home", 1, 0) || at("Trash", 1, 0));
}

static void test_places_are_written_and_read_back(void) {
    static struct deskgrid other;
    char text[1024];
    fresh();
    (void)deskgrid_move(&g, "Trash", 2, 1);
    CHECK(deskgrid_text(&g, text, sizeof text) == strlen(text) && strstr(text, "2 1 Trash\n") != NULL);
    other = (struct deskgrid){0};
    deskgrid_size(&other, 3, 4);
    deskgrid_take(&other, text);
    deskgrid_take(&other, "nonsense\n-1 2 bad\n7 x\n");
    deskgrid_set(&other, five, 5);
    memcpy(&g, &other, sizeof g);
    CHECK(at("Trash", 2, 1) && at("ROOT", 0, 0) && at("Home", 0, 3));
    CHECK(deskgrid_text(&g, text, 12) <= 11); /* cut to whole lines that fit */
}

int main(void) {
    RUN(test_new_icons_go_down_the_first_column_then_the_next);
    RUN(test_an_icon_moves_and_keeps_its_place);
    RUN(test_a_new_icon_takes_no_ones_cell);
    RUN(test_packing_keeps_an_order);
    RUN(test_a_smaller_screen_brings_them_in);
    RUN(test_places_are_written_and_read_back);
    return check_failures != 0;
}
