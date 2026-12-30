/* The named areas' policy lines from an attacker's side (plan X1.4). The
 * policy is root's, but its parser is where a typo or a crafted package file
 * would become a hole: a name that walks out of /dev/area, a path that is not
 * the program it claims, a size that overflows, a hash that is not one. The
 * class is configuration-file injection and the squatting of shared-memory
 * names (System V keys, POSIX shm names). Each case asserts a refusal. */
#include "core/areapolicy.h"

#include <string.h>

#include "ktest.h"

static struct areapolicy_line line;

static int parse(const char *text) {
    memset(&line, 0x5a, sizeof line);
    return areapolicy_parse(text, strlen(text), &line);
}

#define HASH "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"

static void test_the_lines_the_design_writes(void) {
    KTEST_CHECK(parse("area core.servers.audio.playback size=1M rw=/usr/sbin/soundd@sha256:" HASH
                      " rw=/usr/lib/rio/audio/pcmplay\n") == 0);
    KTEST_CHECK(line.op == AREAPOLICY_AREA && strcmp(line.name, "core.servers.audio.playback") == 0);
    KTEST_CHECK(line.size == 1048576u && line.members == 2u);
    KTEST_CHECK(line.member[0].writes && line.member[0].measured && line.member[0].sha256[0] == 0x01 &&
                line.member[0].sha256[31] == 0xef && strcmp(line.member[0].path, "/usr/sbin/soundd") == 0);
    KTEST_CHECK(!line.member[1].measured && strcmp(line.member[1].path, "/usr/lib/rio/audio/pcmplay") == 0);
    KTEST_CHECK(parse("area a size=64K ro=/usr/bin/audiotop") == 0 && line.size == 65536u && !line.member[0].writes);
    KTEST_CHECK(parse("area a-b_c.9 size=4096\tro=/x") == 0 && line.size == 4096u);
    KTEST_CHECK(parse("drop core.servers.audio.playback") == 0 && line.op == AREAPOLICY_DROP);
    KTEST_CHECK(parse("area a size=64M ro=/x") == 0 && line.size == AREAPOLICY_SIZE_MAX);
}

static void test_hostile_names_are_refused(void) {
    static const char *const bad[] = {
        "area  size=1M ro=/x", "area . size=1M ro=/x", "area a. size=1M ro=/x", "area .a size=1M ro=/x",
        "area a..b size=1M ro=/x", "area A size=1M ro=/x", "area a/b size=1M ro=/x", "area ../x size=1M ro=/x",
        "area a-.b size=1M ro=/x", "area _a size=1M ro=/x",
        "area aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa size=1M ro=/x", /* 64 */
        "drop", "drop a b", "drop A",
    };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        KTEST_CHECK(parse(bad[i]) == -1);
    }
    KTEST_CHECK(areapolicy_name_ok("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 63));
    KTEST_CHECK(!areapolicy_name_ok("a\0b", 3) && !areapolicy_name_ok("", 0));
}

static void test_hostile_sizes_are_refused(void) {
    static const char *const bad[] = {
        "area a size=0 ro=/x",        "area a size=65M ro=/x",       "area a size=67108865 ro=/x",
        "area a size=9999999999 ro=/x", "area a size=1KK ro=/x",       "area a size=K ro=/x",
        "area a size=-1 ro=/x",       "area a size=1G ro=/x",        "area a ro=/x size=1M",
        "area a size= ro=/x",         "area a size=1M2 ro=/x",       "area a size=0x10 ro=/x",
    };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        KTEST_CHECK(parse(bad[i]) == -1);
    }
}

static void test_hostile_members_are_refused(void) {
    static const char *const bad[] = {
        "area a size=1M", "area a size=1M rw=relative", "area a size=1M rw=/a/../b", "area a size=1M rw=/a//b",
        "area a size=1M rw=/a/", "area a size=1M rw=/", "area a size=1M rw=/a/./b", "area a size=1M rx=/a",
        "area a size=1M rw=/a@sha256:0123", "area a size=1M rw=/a@sha256:" HASH "0",
        "area a size=1M rw=/a@sha256:0123456789ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef",
        "area a size=1M rw=/a@sha256:g123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
        "area a size=1M rw=@sha256:" HASH, "area a size=1M rw=/a@b", "area a size=1M rw=",
        "areas a size=1M ro=/x", "AREA a size=1M ro=/x",
    };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        KTEST_CHECK(parse(bad[i]) == -1);
    }
}

static void test_too_much_is_refused(void) {
    char text[1024] = "area a size=1M";
    char longpath[300] = "area a size=1M rw=/";
    for (unsigned i = 0; i < AREAPOLICY_MEMBERS_MAX; i++) {
        strcat(text, " ro=/x");
    }
    KTEST_CHECK(parse(text) == 0 && line.members == AREAPOLICY_MEMBERS_MAX);
    strcat(text, " ro=/y");
    KTEST_CHECK(parse(text) == -1);
    memset(longpath + strlen(longpath), 'p', 255);
    KTEST_CHECK(parse(longpath) == -1);
}

/* Bytes that do not belong in a line end it as a refusal: a second line
 * smuggled in, a NUL, a control character. */
static void test_control_bytes_are_refused(void) {
    KTEST_CHECK(parse("area a size=1M ro=/x\narea b size=1M ro=/y") == -1);
    KTEST_CHECK(areapolicy_parse("area a size=1M ro=/x\0y", 22, &line) == -1);
    KTEST_CHECK(parse("area a size=1M ro=/x\r") == -1);
    KTEST_CHECK(parse("area a size=1M ro=/\x7fx") == -1);
    KTEST_CHECK(parse("area a size=1M ro=/\xc3\xa9") == -1);
    KTEST_CHECK(areapolicy_parse(NULL, 5, &line) == -1 && parse("") == -1 && parse("\n") == -1);
}

/* Ports (plan X1.3): the roles are the port's own, an owner is required, and an
 * area's roles or a size on a port line (or a port's roles on an area line)
 * refuse it, so that a line cannot be read as the other kind. */
static void test_port_lines(void) {
    static const char *const bad[] = {
        "port a send=/x", "port a", "port a size=1M owner=/x", "port a rw=/x owner=/y", "port a ro=/x",
        "area a size=1M owner=/x", "area a size=1M send=/x", "port a owner=relative", "port a owner=/x/../y",
        "port a owner=/x@sha256:00", "port A owner=/x", "port a owner=", "port a owners=/x", "port a sender=/x",
    };
    char crowded[1024] = "port a owner=/x";
    for (unsigned i = 0; i < AREAPOLICY_MEMBERS_MAX; i++) { /* the owner and as many senders as members there may be: one too many */
        strcat(crowded, " send=/s");
    }
    KTEST_CHECK(parse(crowded) == -1);
    KTEST_CHECK(parse("port core.servers.display.wayland owner=/sbin/displayd send=/bin/simple-shm@sha256:" HASH
                      "\n") == 0);
    KTEST_CHECK(line.op == AREAPOLICY_PORT && line.size == 0u && line.members == 2u &&
                strcmp(line.name, "core.servers.display.wayland") == 0);
    KTEST_CHECK(line.member[0].owns && !line.member[0].writes && !line.member[0].measured &&
                strcmp(line.member[0].path, "/sbin/displayd") == 0);
    KTEST_CHECK(!line.member[1].owns && line.member[1].writes && line.member[1].measured &&
                line.member[1].sha256[0] == 0x01 && strcmp(line.member[1].path, "/bin/simple-shm") == 0);
    KTEST_CHECK(parse("port a owner=/x") == 0 && line.members == 1u && line.member[0].owns);
    KTEST_CHECK(parse("area a size=4K rw=/x") == 0 && !line.member[0].owns);
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        KTEST_CHECK(parse(bad[i]) == -1);
    }
}

int main(void) {
    KTEST_RUN(test_the_lines_the_design_writes);
    KTEST_RUN(test_hostile_names_are_refused);
    KTEST_RUN(test_hostile_sizes_are_refused);
    KTEST_RUN(test_hostile_members_are_refused);
    KTEST_RUN(test_too_much_is_refused);
    KTEST_RUN(test_control_bytes_are_refused);
    KTEST_RUN(test_port_lines);
    return ktest_failures();
}
