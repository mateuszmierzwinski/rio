/* names, scrollbar, sheet: a path's name, title, folder and temporary file; a scroll bar's thumb; the question's card and its answers, and the box "Go to line" puts on it. */
#include <stdbool.h>
#include <string.h>

#include "check.h"
#include "names.h"
#include "keys.h"
#include "scrollbar.h"
#include "sheet.h"

static void test_leaf(void) {
    CHECK(strcmp(names_leaf("/root/notes/plan.md"), "plan.md") == 0);
    CHECK(strcmp(names_leaf("plan.md"), "plan.md") == 0 && strcmp(names_leaf("/root/dir/"), "") == 0);
}

static void test_titles(void) {
    char title[NAMES_TITLE];
    names_title("/root/plan.md", false, title);
    CHECK(strcmp(title, "plan.md - Notepad") == 0);
    names_title("/root/plan.md", true, title);
    CHECK(strcmp(title, "plan.md* - Notepad") == 0);
    names_title("", false, title);
    CHECK(strcmp(title, "Notepad") == 0); /* no name and no changes: the program's name alone */
    names_title("", true, title);
    CHECK(strcmp(title, "Untitled* - Notepad") == 0);
}

static void test_a_long_name_is_cut_to_fit_the_title(void) {
    char title[NAMES_TITLE];
    names_title("/x/a-very-long-file-name-that-goes-on-and-on-and-on-past-the-title.md", true, title);
    CHECK(strlen(title) < NAMES_TITLE && strstr(title, "...* - Notepad") != NULL && strncmp(title, "a-very-long", 11) == 0);
    names_title("/x/\xc5\xbc\xc5\xbc\xc5\xbc\xc5\xbc\xc5\xbc\xc5\xbc\xc5\xbc\xc5\xbc\xc5\xbc\xc5\xbc\xc5\xbc\xc5\xbc\xc5\xbc\xc5\xbc\xc5\xbc\xc5\xbc\xc5\xbc\xc5\xbc\xc5\xbc\xc5\xbc.md", false, title);
    CHECK(strlen(title) < NAMES_TITLE && strstr(title, "\xc5...") == NULL && strstr(title, "\xbc... - Notepad") != NULL); /* cut between characters */
}

static void test_folders(void) {
    char folder[NAMES_PATH];
    names_folder("/root/notes/plan.md", "/root", folder);
    CHECK(strcmp(folder, "/root/notes") == 0);
    names_folder("/plan.md", "/root", folder);
    CHECK(strcmp(folder, "/") == 0);
    names_folder("", "/root", folder);
    CHECK(strcmp(folder, "/root") == 0);
    names_folder("plan.md", "/root", folder);
    CHECK(strcmp(folder, "/root") == 0);
}

static void test_temporary_names(void) {
    char out[NAMES_PATH], huge[NAMES_PATH + 8];
    CHECK(names_temporary("/root/notes/plan.md", 42, out) && strcmp(out, "/root/notes/.plan.md.42.rio-edit") == 0);
    CHECK(names_temporary("plan.md", 7, out) && strcmp(out, ".plan.md.7.rio-edit") == 0);
    memset(huge, 'a', sizeof huge - 1u);
    huge[0] = '/', huge[sizeof huge - 1u] = '\0';
    CHECK(!names_temporary(huge, 1, out)); /* too long a path has no temporary file: the save is refused */
}

static void test_a_scroll_bar(void) {
    struct scrollbar s = {.track = 200, .total = 1000, .shown = 250, .at = 0};
    CHECK(scrollbar_furthest(&s) == 750 && scrollbar_thumb_length(&s) == 50 && scrollbar_thumb_at(&s) == 0);
    s.at = 750;
    CHECK(scrollbar_thumb_at(&s) == 150);
    s.at = 375;
    CHECK(scrollbar_thumb_at(&s) == 75 && scrollbar_scroll_for(&s, 75) == 375);
    CHECK(scrollbar_scroll_for(&s, -20) == 0 && scrollbar_scroll_for(&s, 5000) == 750);
    CHECK(scrollbar_clamp(&s, -5) == 0 && scrollbar_clamp(&s, 9999) == 750 && scrollbar_clamp(&s, 10) == 10);
}

static void test_a_scroll_bar_with_nothing_to_scroll(void) {
    struct scrollbar s = {.track = 200, .total = 100, .shown = 250, .at = 40};
    CHECK(scrollbar_furthest(&s) == 0 && scrollbar_thumb_length(&s) == 200 && scrollbar_thumb_at(&s) == 0);
    CHECK(scrollbar_scroll_for(&s, 50) == 0 && scrollbar_clamp(&s, 40) == 0);
    s = (struct scrollbar){.track = 200, .total = 1000000, .shown = 250, .at = 999750};
    CHECK(scrollbar_thumb_length(&s) == SCROLLBAR_THUMB_MIN && scrollbar_thumb_at(&s) == 200 - SCROLLBAR_THUMB_MIN); /* a long page: the thumb stays big enough to hold */
    s = (struct scrollbar){.track = 10, .total = 1000, .shown = 100, .at = 0};
    CHECK(scrollbar_thumb_length(&s) == 10 && scrollbar_scroll_for(&s, 3) == 0); /* a track shorter than a thumb */
    s = (struct scrollbar){0};
    CHECK(scrollbar_thumb_length(&s) == 0 && scrollbar_thumb_at(&s) == 0);
}

static void test_the_sheet_stands_in_the_middle(void) {
    struct canvas_rect card = sheet_card(800, 624, 24);
    struct canvas_rect save = sheet_button(card, SHEET_SAVE), cancel = sheet_button(card, SHEET_CANCEL);
    CHECK(card.w == SHEET_W && card.h == SHEET_H && card.x == (800 - SHEET_W) / 2 && card.y == 24 + (600 - SHEET_H) / 2);
    CHECK(save.x >= card.x && cancel.x + cancel.w <= card.x + card.w && save.x + save.w < sheet_button(card, SHEET_DISCARD).x);
    CHECK(save.y + save.h <= card.y + card.h && save.w == SHEET_BUTTON_W && save.h == SHEET_BUTTON_H);
    CHECK(sheet_button(card, SHEET_NO_ANSWER).w == 0 && sheet_button(card, SHEET_ANSWERS).w == 0);
}

static void test_the_sheets_answers(void) {
    struct canvas_rect card = sheet_card(800, 624, 24);
    struct canvas_rect discard = sheet_button(card, SHEET_DISCARD);
    CHECK(sheet_answer_at(card, discard.x + 5, discard.y + 5) == SHEET_DISCARD);
    CHECK(sheet_answer_at(card, sheet_button(card, SHEET_SAVE).x, sheet_button(card, SHEET_SAVE).y) == SHEET_SAVE);
    CHECK(sheet_answer_at(card, sheet_button(card, SHEET_CANCEL).x + 1, discard.y + SHEET_BUTTON_H - 1) == SHEET_CANCEL);
    CHECK(sheet_answer_at(card, card.x + 2, card.y + 2) == SHEET_NO_ANSWER);                 /* on the card, on no button */
    CHECK(sheet_answer_at(card, discard.x + discard.w + 2, discard.y + 5) == SHEET_NO_ANSWER); /* between two buttons */
    CHECK(sheet_answer_at(card, 0, 0) == SHEET_NO_ANSWER);
    CHECK(sheet_answer_of_key(KEY_RETURN) == SHEET_SAVE && sheet_answer_of_key(KEY_ESCAPE) == SHEET_CANCEL);
    CHECK(sheet_answer_of_key('d') == SHEET_DISCARD && sheet_answer_of_key('N') == SHEET_DISCARD);
    CHECK(sheet_answer_of_key('s') == SHEET_NO_ANSWER && sheet_answer_of_key(KEY_TAB) == SHEET_NO_ANSWER); /* any other key answers nothing */
    CHECK(strcmp(sheet_label(SHEET_SAVE), "Save") == 0 && sheet_label(SHEET_NO_ANSWER)[0] == '\0' && sheet_label(SHEET_ANSWERS)[0] == '\0');
}

static void test_the_goto_box_lies_on_the_card(void) {
    struct canvas_rect card = sheet_card(800, 600, 24), box = sheet_field(card);
    CHECK(box.x > card.x && box.x + box.w < card.x + card.w && box.y > card.y && box.y + box.h < card.y + card.h);
    CHECK(box.w > 100 && box.h >= 24);
}

int main(void) {
    test_the_goto_box_lies_on_the_card();
    test_leaf();
    test_titles();
    test_a_long_name_is_cut_to_fit_the_title();
    test_folders();
    test_temporary_names();
    test_a_scroll_bar();
    test_a_scroll_bar_with_nothing_to_scroll();
    test_the_sheet_stands_in_the_middle();
    test_the_sheets_answers();
    return CHECKS_DONE();
}
