/* The adversarial cases (CLAUDE.md Rule 25). rio-archive opens files from
 * anywhere and hands them to bsdtar: what reaches it from outside is the
 * archive's bytes and names, what bsdtar prints about them, its own
 * command line, and the folder it extracts into. The classes that have
 * bitten archive tools elsewhere, each tried here:
 *
 *   - path traversal on extraction ("zip slip", CVE-2018-1002200 and its
 *     many kin in unzip, tar, 7-Zip, WinRAR's CVE-2018-20250): names from
 *     the root, names with "..", Windows names with drives and backslashes;
 *   - links pointing outside the folder, then written through (tar's
 *     CVE-2001-1267 line, libarchive's CVE-2016-5418, 7-Zip's CVE-2022-29072
 *     neighbours): left out by name, with names that are also patterns;
 *   - decompression bombs (42.zip, CVE-2019-9674 in zipfile): asked about,
 *     with numbers that cannot be made to wrap;
 *   - names read as options (tar's --checkpoint-action wildcard injection,
 *     "-" as standard input, "@archive" in bsdtar) or as patterns;
 *   - trusting a suffix (a script named .zip) and reading past a short file
 *     while looking for a mark;
 *   - a parser trusting another program's output: overlong lines, numbers
 *     past what fits, embedded 0 bytes, garbage, and listings without end;
 *   - an archive's names reaching the screen as terminal escapes;
 *   - writing over what is there, or through a link planted under the
 *     name about to be made.
 *
 * Built with the address sanitizer or not, nothing here may read or write
 * out of bounds; every case also states what must come out. */
#define _GNU_SOURCE
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "args.h"
#include "check.h"
#include "command.h"
#include "entries.h"
#include "flow.h"
#include "fmt.h"
#include "kind.h"
#include "layout.h"
#include "mtree.h"
#include "names.h"
#include "outname.h"
#include "pattern.h"
#include "place.h"
#include "plan.h"
#include "safe.h"
#include "select.h"
#include "tail.h"
#include "tools.h"
#include "tree.h"

#define ZIP "PK\x03\x04\n"

static char fake[PATH_MAX];
static char tmp[512];
static uint32_t seed = 0x2026c0deu;

/* The same "random" bytes on every run. */
static uint32_t next_random(void) {
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
}

static void a_folder_for_this_test(const char *name) {
    snprintf(tmp, sizeof tmp, "%s/cve-%s-%d", getenv("TEST_TMPDIR") != NULL ? getenv("TEST_TMPDIR") : "/tmp", name, (int)getpid());
    CHECK(mkdir(tmp, 0755) == 0);
}

static void write_file(const char *path, const char *text) {
    FILE *file = fopen(path, "wb");
    CHECK(file != NULL && fwrite(text, 1, strlen(text), file) == strlen(text));
    if (file != NULL) {
        fclose(file);
    }
}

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

static bool said(const struct flow *f, const char *words) {
    for (uint32_t i = 0; i < f->lines; i++) {
        if (strstr(f->said[i], words) != NULL) {
            return true;
        }
    }
    return false;
}

/* An "archive" with this script opened through the stand-in; its path into `path`. */
static void open_script(struct flow *f, struct archive *a, const char *name, const char *script, char *path, size_t room) {
    snprintf(path, room, "%s/%s", tmp, name);
    write_file(path, script);
    flow_init(f, fake, "/bin/cat");
    archive_init(a);
    (void)flow_open(f, a, path);
    while (flow_poll(f, 100)) {
    }
}

/* Whether the stand-in was ever asked to extract from the archive at `path`. */
static bool extraction_was_asked(const char *path) {
    char words[1200];
    snprintf(words, sizeof words, "%s.words", path);
    return access(words, F_OK) == 0;
}

/* ── names that land outside the folder ────────────────────────────────── */

static const char *const slips[] = {
    "../evil",          "../../../../etc/cron.d/x", "a/../../evil", "a/b/../../../evil", "..",        "a/..",
    "./../evil",        "a/./../../evil",           "/etc/passwd",  "//etc/passwd",      "/",         "",
    "..\\evil",         "a\\..\\..\\evil",          "C:\\Windows\\x", "c:evil",          "\\\\host\\share\\x", "\\evil",
    "a/..\\../evil",    "dir/sub/../../..",
};

static void test_zip_slip_names_are_refused(void) {
    for (size_t i = 0; i < sizeof slips / sizeof slips[0]; i++) {
        CHECK(safe_name(slips[i]) != NAME_FINE);
    }
    CHECK(safe_name("a..b/c") == NAME_FINE && safe_name(".../x") == NAME_FINE && safe_name("a/.../b") == NAME_FINE);
}

/* Every slip as bsdtar -t would print it, plain and with each byte in octal: the first bad one refuses. */
static void test_zip_slip_in_the_names_pass(void) {
    struct names n;
    char line[512];
    for (size_t i = 0; i < sizeof slips / sizeof slips[0]; i++) {
        size_t made = 0;
        names_init(&n);
        names_feed(&n, "fine.txt\n", 9);
        for (const char *c = slips[i]; *c != '\0'; c++) {
            made += (size_t)snprintf(line + made, sizeof line - made, *c == '\\' ? "\\\\" : (i % 2u) != 0 ? "\\%03o" : "%c", (unsigned char)*c);
        }
        line[made++] = '\n';
        names_feed(&n, line, made);
        names_end(&n);
        CHECK(n.refused && n.seen == 2);
    }
}

static void test_zip_slip_stops_before_bsdtar_extracts(void) {
    struct flow f;
    struct archive a;
    char path[1024], victim[1024];
    a_folder_for_this_test("slip");
    snprintf(victim, sizeof victim, "%s/../cve-slip-victim-%d", tmp, (int)getpid());
    open_script(&f, &a, "slip.zip", ZIP "M #mtree\nM ./ok type=file size=1\nM ./victim type=file size=1\nT ok\nT ../victim\nX x ok\n", path,
                sizeof path);
    CHECK(a.listed && flow_extract(&f, &a, tmp, NULL, NULL, 0));
    while (flow_poll(&f, 100)) {
    }
    CHECK(f.end == FLOW_FAILED && said(&f, "Nothing was extracted") && said(&f, "../victim"));
    CHECK(!extraction_was_asked(path) && access(victim, F_OK) != 0);
    flow_free(&f);
    archive_free(&a);
}

/* A listing that itself names a slip (were its writer ever to stop tidying names) refuses the plan as well. */
static void test_zip_slip_in_the_listing_refuses_the_plan(void) {
    static const char listing[] = "#mtree\n./ok type=file size=1\n../../evil type=file size=1\n./a/../../b type=file size=1\n";
    struct mtree m;
    struct entries list;
    struct plan p;
    mtree_init(&m);
    entries_init(&list);
    mtree_feed(&m, listing, sizeof listing - 1u, &list);
    plan_make(&p, &list, NULL, 0);
    CHECK(list.n == 3 && plan_refused(&p) && p.bad_name && p.bad_entry == 1 && p.why == NAME_CLIMBS);
    entries_free(&list);
}

/* ── links ─────────────────────────────────────────────────────────────── */

static void test_links_out_are_left_out_exactly(void) {
    static const char *const out_targets[] = {"/etc/shadow", "../../../root/.ssh", "..", "a/../../..", "C:\\x", "\\x", "", "x/../../y/../.."};
    struct entries list;
    struct plan p;
    char name[32];
    const char *leave[PLAN_LEFT_MAX];
    struct command c;
    struct command_extract what = {.archive = "/a.zip", .folder = "/out", .keep = true, .leave = leave};
    entries_init(&list);
    for (uint32_t i = 0; i < sizeof out_targets / sizeof out_targets[0]; i++) {
        const struct entry_fields link = {.name = name, .link = out_targets[i], .type = ENTRY_LINK};
        snprintf(name, sizeof name, "l*%u?[x]", (unsigned)i);
        CHECK(!safe_link(name, out_targets[i]));
        CHECK(entries_add(&list, &link));
    }
    plan_make(&p, &list, NULL, 0);
    CHECK(p.lefts == list.n && p.wanted == 0 && !plan_refused(&p));
    what.leaves = plan_left_names(&p, &list, leave);
    CHECK(command_extract(&c, "/usr/bin/bsdtar", &what));
    CHECK(strcmp(c.word[9], "--exclude") == 0 && strcmp(c.word[10], "^l\\*0\\?\\[x\\]$") == 0);
    command_free(&c);
    entries_free(&list);
}

/* The exclusion of one link must not leave out its namesakes: the pattern is pinned at both ends. */
static void test_an_exclusion_is_one_entry_only(void) {
    char out[PATTERN_MAX];
    CHECK(pattern_exactly("abs", out, sizeof out) && out[0] == '^' && out[strlen(out) - 1u] == '$');
    CHECK(pattern_exactly("a$", out, sizeof out) && strcmp(out, "^a\\$$") == 0);
}

/* Any name at all: undoing the escapes gives the name back, and no special byte stands bare. */
static void test_patterns_of_random_names(void) {
    char name[64], out[PATTERN_MAX], back[64];
    for (int round = 0; round < 3000; round++) {
        size_t length = 1u + next_random() % 40u, made = 0;
        for (size_t i = 0; i < length; i++) {
            name[i] = "ab*?[]\\^$/-.{}!\n \xc5"[next_random() % 18u];
        }
        name[length] = '\0';
        CHECK(pattern_exactly(name, out, sizeof out));
        for (size_t i = 1; out[i + 1u] != '\0'; i++) {
            bool special = strchr("*?[]^$", out[i]) != NULL;
            CHECK(!special || out[i - 1u] == '\\');
            i += out[i] == '\\' ? 1u : 0u;
            back[made++] = out[i];
        }
        back[made] = '\0';
        CHECK(strcmp(back, name) == 0);
    }
}

/* ── bombs ─────────────────────────────────────────────────────────────── */

static void test_bombs_are_asked_about(void) {
    const uint64_t gib = 1ull << 30;
    CHECK(safe_bomb(4503599627370496ull, 42374, UINT64_MAX) == BOMB_RATIO); /* 42.zip: 4.5 PB out of 42 kB */
    CHECK(safe_bomb(10 * gib, gib, 5 * gib) == BOMB_NO_ROOM);
    CHECK(safe_bomb(UINT64_MAX, 1, UINT64_MAX) == BOMB_RATIO);
    CHECK(safe_bomb(UINT64_MAX, 0, UINT64_MAX - 1u) == BOMB_NO_ROOM);
    CHECK(safe_bomb(gib, gib, gib) == BOMB_NONE);
}

/* Sizes that would wrap a 64-bit sum do not make a bomb look small. */
static void test_sizes_cannot_be_made_to_wrap(void) {
    static const char listing[] = "#mtree\n./a type=file size=18446744073709551615\n./b type=file size=18446744073709551615\n"
                                  "./c type=file size=99999999999999999999999999\n./d type=file size=-5\n./e type=file size=0x10\n";
    struct mtree m;
    struct entries list;
    struct plan p;
    mtree_init(&m);
    entries_init(&list);
    mtree_feed(&m, listing, sizeof listing - 1u, &list);
    plan_make(&p, &list, NULL, 0);
    CHECK(list.n == 2 && m.refused == 3 && list.unpacked == UINT64_MAX && p.unpacked == UINT64_MAX);
    CHECK(safe_bomb(p.unpacked, 100, 1ull << 40) == BOMB_NO_ROOM);
    entries_free(&list);
}

static void test_a_bomb_stops_until_answered(void) {
    struct flow f;
    struct archive a;
    char path[1024];
    a_folder_for_this_test("bomb");
    open_script(&f, &a, "42.zip", ZIP "M #mtree\nM ./0.dll type=file size=4503599627370496\nT 0.dll\nX x 0.dll\n", path, sizeof path);
    CHECK(flow_extract(&f, &a, tmp, NULL, NULL, 0));
    while (flow_poll(&f, 100)) {
    }
    CHECK(f.stage == FLOW_ASKING && said(&f, "4.0 PiB") && !extraction_was_asked(path));
    flow_cancel(&f); /* cancelling a question is the answer no */
    CHECK(f.end == FLOW_CANCELLED && !extraction_was_asked(path));
    flow_free(&f);
    archive_free(&a);
}

/* ── names as options ──────────────────────────────────────────────────── */

static const char *const options[] = {"-P", "--to-command=sh", "--use-compress-program=sh -c id", "-C", "-", "--", "-xf", "@/etc/shadow", "-T/etc/shadow"};

static void test_entry_names_are_never_options(void) {
    struct command c;
    const struct command_extract what = {.archive = "-P", .folder = "-C", .only = options, .onlys = 9, .leave = options, .leaves = 9};
    bool after_dashes = false;
    CHECK(command_extract(&c, "/usr/bin/bsdtar", &what));
    CHECK(strcmp(c.word[2], "./-P") == 0 && strcmp(c.word[4], "./-C") == 0);
    for (size_t i = 8; i < c.words; i++) {
        if (!after_dashes && strcmp(c.word[i], "--") == 0) {
            after_dashes = true;
        } else if (after_dashes) {
            CHECK(strncmp(c.word[i], "./", 2) == 0);
        } else {
            CHECK(strcmp(c.word[i], "--exclude") == 0 || c.word[i][0] == '^');
        }
    }
    CHECK(after_dashes);
    command_free(&c);
}

static void test_packed_names_are_never_options(void) {
    struct command c;
    static const char *const nested[] = {"../outside"}, *const rooted[] = {"/etc/shadow"};
    static const char *const names[] = {"-P", "--to-command=sh", "--checkpoint-action=exec=sh", "-C", "-", "--", "-cf", "@list", "-T"};
    CHECK(command_create(&c, "/usr/bin/bsdtar", "--checkpoint-action=exec=sh.zip", "-C", names, 9) && c.words == 17);
    CHECK(strcmp(c.word[3], "./--checkpoint-action=exec=sh.zip") == 0 && strcmp(c.word[5], "./-C") == 0 && strcmp(c.word[7], "--") == 0);
    for (size_t i = 8; i < c.words; i++) {
        CHECK(c.word[i][0] != '-' && c.word[i][0] != '@');
    }
    command_free(&c);
    CHECK(!command_create(&c, "/usr/bin/bsdtar", "/x.zip", "/home", nested, 1)); /* only names in the folder */
    command_free(&c);
    CHECK(!command_create(&c, "/usr/bin/bsdtar", "/x.zip", "/home", rooted, 1));
    command_free(&c);
}

static void test_archive_paths_are_never_options(void) {
    struct command c;
    CHECK(command_list(&c, "/usr/bin/bsdtar", "-") && strcmp(c.word[5], "@./-") == 0); /* not standard input */
    command_free(&c);
    CHECK(command_names(&c, "/usr/bin/bsdtar", "--help") && strcmp(c.word[2], "./--help") == 0);
    command_free(&c);
    CHECK(command_unpack(&c, "/usr/bin/bsdcat", "-h") && strcmp(c.word[1], "./-h") == 0);
    command_free(&c);
}

/* No command built here ever holds -P, whatever it is built from. */
static void test_minus_p_is_never_given(void) {
    static const char *const only[] = {"a"};
    const struct command_extract what = {.archive = "/a", .folder = "/b", .keep = true, .only = only, .onlys = 1, .leave = only, .leaves = 1};
    struct command c[5];
    CHECK(command_list(&c[0], "T", "/a") && command_names(&c[1], "T", "/a") && command_extract(&c[2], "T", &what));
    CHECK(command_create(&c[3], "T", "/o.zip", "/b", only, 1) && command_unpack(&c[4], "T", "/a"));
    for (int i = 0; i < 5; i++) {
        for (size_t w = 0; w < c[i].words; w++) {
            CHECK(strcmp(c[i].word[w], "-P") != 0 && strcmp(c[i].word[w], "--absolute-paths") != 0 && strstr(c[i].word[w], "insecure") == NULL);
        }
        command_free(&c[i]);
    }
}

/* More names than can be handed over refuse the command: it is never run with only some of them. */
static void test_too_many_names_refuse_the_command(void) {
    static const char *only[COMMAND_WORDS_MAX + 10u];
    struct command_extract what = {.archive = "/a", .folder = "/b", .only = only, .onlys = COMMAND_WORDS_MAX + 10u};
    struct command c;
    for (size_t i = 0; i < COMMAND_WORDS_MAX + 10u; i++) {
        only[i] = "name";
    }
    CHECK(!command_extract(&c, "T", &what) && c.failed);
    command_free(&c);
}

static void test_tools_are_never_looked_for_along_the_path(void) {
    CHECK(strcmp(tools_path("bsdtar", TOOLS_BSDTAR), TOOLS_BSDTAR) == 0);
    CHECK(strcmp(tools_path("../bsdtar", TOOLS_BSDTAR), TOOLS_BSDTAR) == 0);
    CHECK(TOOLS_BSDTAR[0] == '/' && TOOLS_BSDCAT[0] == '/' && TOOLS_FILES[0] == '/');
}

/* ── the kind is told by the bytes ─────────────────────────────────────── */

static void test_a_suffix_alone_is_not_believed(void) {
    struct flow f;
    struct archive a;
    char path[1024];
    a_folder_for_this_test("kind");
    open_script(&f, &a, "script.zip", "#!/bin/sh\nrm -rf /\n", path, sizeof path);
    CHECK(f.end == FLOW_FAILED && !a.listed && a.kind == KIND_UNKNOWN && said(&f, "not an archive"));
    open_script(&f, &a, "picture.png", ZIP "M #mtree\nM ./a type=file size=1\n", path, sizeof path);
    CHECK(f.end == FLOW_WELL && a.listed && a.kind == KIND_ZIP && a.entries.n == 1); /* and a zip under another name is a zip */
    flow_free(&f);
    archive_free(&a);
}

/* Every mark cut short at every length, in memory of exactly that size: nothing is read past it. */
static void test_truncated_files(void) {
    static const char *const marks[] = {"PK\x03\x04", "PK\x05\x06", "7z\xbc\xaf\x27\x1c", "\x1f\x8b", "BZh", "\xfd\x37zXZ", "\x5d\x00\x00\x80\x00"};
    uint8_t tar[KIND_HEAD] = {0};
    memcpy(tar + 257, "ustar", 5);
    for (size_t m = 0; m < sizeof marks / sizeof marks[0]; m++) {
        for (size_t n = 0; n < strlen(marks[m]); n++) {
            uint8_t *exact = malloc(n != 0 ? n : 1u);
            memcpy(exact, marks[m], n);
            CHECK(kind_of_bytes(exact, n) == KIND_UNKNOWN);
            free(exact);
        }
    }
    for (size_t n = 0; n < 262; n++) {
        uint8_t *exact = malloc(n != 0 ? n : 1u);
        memcpy(exact, tar, n);
        CHECK(kind_of_bytes(exact, n) == KIND_UNKNOWN);
        free(exact);
    }
}

static void test_random_bytes_are_seldom_an_archive(void) {
    uint8_t bytes[KIND_HEAD];
    uint32_t taken = 0;
    for (int round = 0; round < 5000; round++) {
        size_t n = next_random() % (KIND_HEAD + 1u);
        for (size_t i = 0; i < n; i++) {
            bytes[i] = (uint8_t)next_random();
        }
        taken += kind_of_bytes(bytes, n) != KIND_UNKNOWN ? 1u : 0u;
    }
    CHECK(taken < 10u);
}

/* ── hostile listings ──────────────────────────────────────────────────── */

/* What must hold of the entries whatever was read. */
static void check_entries(const struct entries *list) {
    CHECK(list->n <= ENTRIES_MAX && list->used <= ENTRIES_TEXT_MAX);
    for (uint32_t i = 0; i < list->n; i++) {
        size_t length = strlen(entries_name(list, i));
        CHECK(length != 0 && length < ENTRY_NAME_MAX && strlen(entries_link(list, i)) < ENTRY_NAME_MAX);
        CHECK(list->e[i].type <= ENTRY_OTHER);
    }
}

static void test_garbage_listings(void) {
    static char garbage[6000];
    static const char alphabet[] = "./ \\\n\t=0123456789#abtypesizelinktimefd\0\x80\xff-";
    struct mtree m;
    struct entries list;
    for (int round = 0; round < 300; round++) {
        size_t n = next_random() % sizeof garbage, start = (round % 2) != 0 ? (size_t)snprintf(garbage, sizeof garbage, "#mtree\n") : 0;
        for (size_t i = start; i < n; i++) {
            garbage[i] = (round % 3) != 0 ? alphabet[next_random() % (sizeof alphabet - 1u)] : (char)next_random();
        }
        mtree_init(&m);
        entries_init(&list);
        mtree_feed(&m, garbage, n > start ? n : start, &list);
        mtree_end(&m, &list);
        check_entries(&list);
        CHECK(m.have == 0 && ((round % 2) != 0 || n < 7 || list.n == 0 || memcmp(garbage, "#mtree", 6) == 0));
        entries_free(&list);
    }
}

static void test_overlong_lines_and_embedded_zeros(void) {
    static char text[MTREE_LINE_MAX * 4u];
    struct mtree m;
    struct entries list;
    size_t n = (size_t)snprintf(text, sizeof text, "#mtree\n");
    memset(text + n, 'A', MTREE_LINE_MAX * 3u); /* one line three times the bound, with no end yet */
    n += MTREE_LINE_MAX * 3u;
    mtree_init(&m);
    entries_init(&list);
    mtree_feed(&m, text, n, &list);
    CHECK(m.have <= MTREE_LINE_MAX && list.n == 0);
    mtree_feed(&m, "\n./a\0b type=file\n./ok\\000 type=file\n./good type=file size=1\n", 59, &list);
    mtree_end(&m, &list);
    CHECK(list.n == 1 && m.refused == 3 && strcmp(entries_name(&list, 0), "good") == 0);
    entries_free(&list);
}

/* A listing with more entries than are kept: 20000 kept, the rest counted, their bytes too. */
static void test_a_listing_without_end(void) {
    struct mtree m;
    struct entries list;
    char line[64];
    mtree_init(&m);
    entries_init(&list);
    mtree_feed(&m, "#mtree\n", 7, &list);
    for (uint32_t i = 0; i < ENTRIES_MAX + 5000u; i++) {
        int n = snprintf(line, sizeof line, "./f%u type=file size=3\n", (unsigned)i);
        mtree_feed(&m, line, (size_t)n, &list);
    }
    CHECK(list.n == ENTRIES_MAX && list.more == 5000 && entries_total(&list) == ENTRIES_MAX + 5000u);
    CHECK(list.unpacked == 3ull * (ENTRIES_MAX + 5000u));
    check_entries(&list);
    entries_free(&list);
}

/* What bsdtar prints when it fails is not a listing, even when it looks like entries. */
static void test_error_text_is_not_a_listing(void) {
    static const char text[] = "bsdtar: Error opening archive: Unrecognized archive format\n./evil type=file size=1\n";
    struct mtree m;
    struct entries list;
    mtree_init(&m);
    entries_init(&list);
    mtree_feed(&m, text, sizeof text - 1u, &list);
    mtree_end(&m, &list);
    CHECK(m.state == MTREE_NOT_MTREE && list.n == 0);
    entries_free(&list);
}

static void test_garbage_names(void) {
    static char garbage[NAMES_LINE_MAX * 3u];
    struct names n;
    char verdict[FLOW_LINE];
    for (int round = 0; round < 200; round++) {
        size_t length = next_random() % sizeof garbage;
        for (size_t i = 0; i < length; i++) {
            garbage[i] = (round % 2) != 0 ? "a/.\\\n0123"[next_random() % 9u] : (char)next_random();
        }
        names_init(&n);
        names_feed(&n, garbage, length);
        names_end(&n);
        names_verdict(&n, verdict, sizeof verdict);
        CHECK(n.have == 0 && strlen(n.shown) < NAMES_SHOWN && strlen(verdict) < sizeof verdict);
        CHECK(n.refused == (verdict[0] != '\0'));
        for (const char *c = n.shown; *c != '\0'; c++) {
            CHECK((unsigned char)*c >= 0x20u && *c != 0x7f);
        }
    }
}

/* ── what reaches the screen ───────────────────────────────────────────── */

static void test_tool_output_is_only_text(void) {
    static char garbage[4096];
    struct tail t;
    char text[TAIL_LINES * TAIL_LINE + 8];
    tail_init(&t, 'x');
    tail_feed(&t, "x \033]0;owned\007\nbsdtar: \033[2J\033[H\r\x9b" "31m: bad\n", 39);
    CHECK(t.counted == 1 && strchr(tail_line(&t, 0), '\033') == NULL && strchr(tail_line(&t, 0), '\r') == NULL);
    for (int round = 0; round < 200; round++) {
        for (size_t i = 0; i < sizeof garbage; i++) {
            garbage[i] = (char)next_random();
        }
        tail_feed(&t, garbage, next_random() % sizeof garbage);
    }
    tail_end(&t);
    CHECK(tail_text(&t, text, sizeof text) <= TAIL_LINES);
    for (const char *c = text; *c != '\0'; c++) {
        CHECK(*c == '\n' || ((unsigned char)*c >= 0x20u && *c != 0x7f));
    }
}

/* ── nothing that is there is written over ─────────────────────────────── */

static void test_unpacking_never_writes_through_a_link(void) {
    struct flow f;
    struct archive a;
    char path[1024], victim[1024], link[1024], made[1024];
    a_folder_for_this_test("through");
    snprintf(victim, sizeof victim, "%s/victim", tmp);
    snprintf(link, sizeof link, "%s/secret.txt", tmp);
    write_file(victim, "untouched");
    CHECK(symlink(victim, link) == 0); /* planted under the very name the unpacked file would get */
    open_script(&f, &a, "secret.txt.gz", "\x1f\x8b\nE list 1\n", path, sizeof path);
    CHECK(a.single && flow_extract_here(&f, &a));
    while (flow_poll(&f, 100)) {
    }
    snprintf(made, sizeof made, "%s/secret (2).txt", tmp);
    CHECK(f.end == FLOW_WELL && strcmp(f.made, made) == 0 && strcmp(read_file(victim), "untouched") == 0);
    flow_free(&f);
    archive_free(&a);
}

static void test_extracting_always_keeps_what_is_there(void) {
    struct flow f;
    struct archive a;
    char path[1024], words[1200];
    a_folder_for_this_test("keep");
    open_script(&f, &a, "a.zip", ZIP "M #mtree\nM ./a type=file size=1\nT a\nX x a\n", path, sizeof path);
    CHECK(flow_extract(&f, &a, tmp, NULL, NULL, 0));
    while (flow_poll(&f, 100)) {
    }
    snprintf(words, sizeof words, "%s.words", path);
    CHECK(f.end == FLOW_WELL && strstr(read_file(words), "\n-k\n") != NULL);
    flow_free(&f);
    archive_free(&a);
}

/* ── the command line and the smaller parts ────────────────────────────── */

static void test_random_command_lines(void) {
    static const char *const words[] = {"-compress", "-extract-here", "--", "zip", "tar.gz", "", "-", "a", "-P", "7z", "rar", "/x/y"};
    char *argv[8];
    struct args args;
    for (int round = 0; round < 3000; round++) {
        int argc = 1 + (int)(next_random() % 7u);
        argv[0] = "rio-archive";
        for (int i = 1; i < argc; i++) {
            argv[i] = (char *)words[next_random() % 12u];
        }
        if (!args_parse(argc, argv, &args)) {
            continue;
        }
        CHECK(args.mode != ARGS_COMPRESS || (args.suffix != NULL && args.paths > 0 && args.path[0][0] != '\0'));
        CHECK(args.mode == ARGS_WINDOW || args.mode == ARGS_COMPRESS || (args.file != NULL && args.file[0] != '\0'));
    }
}

static void test_made_names_stay_in_their_folder(void) {
    char folder[64], name[64], out[128];
    static const char *const hostile[] = {"/a/..", "/a/.", "/", "//", "a/b", "", "/a/b/../.."};
    for (size_t i = 0; i < sizeof hostile / sizeof hostile[0]; i++) {
        CHECK(!out_split(hostile[i], folder, sizeof folder, name, sizeof name));
    }
    CHECK(out_split("/home/x/..tar.gz", folder, sizeof folder, name, sizeof name) && out_stem(name, out, sizeof out));
    CHECK(strchr(out, '/') == NULL && strcmp(out, ".") == 0);
    CHECK(out_unpacked("..gz", out, sizeof out) && strcmp(out, ".") == 0); /* the name is still refused below */
    CHECK(place_new_file("/tmp", "", out, sizeof out) < 0);
    CHECK(!out_numbered("/home", "", "", 1, out, sizeof out));
}

static void test_the_small_parts_hold_their_bounds(void) {
    const struct layout l = layout_of(INT32_MAX, INT32_MIN);
    struct selection s = {0};
    char size[FMT_SIZE], date[FMT_DATE];
    CHECK(l.h == LAYOUT_H_MIN && layout_row_at(&l, INT32_MAX, INT32_MAX, INT32_MAX) == -1);
    CHECK(layout_scroll(&l, INT32_MAX, INT32_MAX) >= 0 && layout_scroll(&l, -5, -5) == 0);
    CHECK(selection_over(&s, 8));
    selection_click(&s, UINT32_MAX, true, true);
    CHECK(s.count == 0);
    selection_free(&s);
    fmt_size(UINT64_MAX, size, sizeof size);
    fmt_date(INT64_MIN, date, sizeof date);
    CHECK(strlen(size) < FMT_SIZE && date[0] == '\0');
}

static void run_names_and_links(void) {
    RUN(test_zip_slip_names_are_refused);
    RUN(test_zip_slip_in_the_names_pass);
    RUN(test_zip_slip_stops_before_bsdtar_extracts);
    RUN(test_zip_slip_in_the_listing_refuses_the_plan);
    RUN(test_links_out_are_left_out_exactly);
    RUN(test_an_exclusion_is_one_entry_only);
    RUN(test_patterns_of_random_names);
}

static void run_bombs_and_options(void) {
    RUN(test_bombs_are_asked_about);
    RUN(test_sizes_cannot_be_made_to_wrap);
    RUN(test_a_bomb_stops_until_answered);
    RUN(test_entry_names_are_never_options);
    RUN(test_packed_names_are_never_options);
    RUN(test_archive_paths_are_never_options);
    RUN(test_minus_p_is_never_given);
    RUN(test_too_many_names_refuse_the_command);
    RUN(test_tools_are_never_looked_for_along_the_path);
}

static void run_kinds_and_listings(void) {
    RUN(test_a_suffix_alone_is_not_believed);
    RUN(test_truncated_files);
    RUN(test_random_bytes_are_seldom_an_archive);
    RUN(test_garbage_listings);
    RUN(test_overlong_lines_and_embedded_zeros);
    RUN(test_a_listing_without_end);
    RUN(test_error_text_is_not_a_listing);
    RUN(test_garbage_names);
    RUN(test_tool_output_is_only_text);
}

static void run_the_disk_and_the_rest(void) {
    RUN(test_unpacking_never_writes_through_a_link);
    RUN(test_extracting_always_keeps_what_is_there);
    RUN(test_random_command_lines);
    RUN(test_made_names_stay_in_their_folder);
    RUN(test_the_small_parts_hold_their_bounds);
}

int main(int argc, char **argv) {
    if (argc < 2 || realpath(argv[1], fake) == NULL) {
        fprintf(stderr, "usage: cve_test <the stand-in for bsdtar>\n");
        return 2;
    }
    run_names_and_links();
    run_bombs_and_options();
    run_kinds_and_listings();
    run_the_disk_and_the_rest();
    return check_failures != 0;
}
