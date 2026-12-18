/* KDL's command registry, parser and dispatcher (core/kdl_cmd.h, plan K3.4).
 *
 * Output is captured through a fake 16550 behind kdl_io, so each test sees
 * the exact bytes KDL would send: the frame, the records and the rc. */
#include "core/kdl_cmd.h"
#include "core/errno.h"
#include "core/kdl_io.h"
#include "ktest.h"
#include <string.h>

static char wire[4096];
static size_t wire_len;

static uint8_t fake_read(void *self, uint32_t reg) {
    (void)self;
    return reg == KDL_UART_LSR ? KDL_LSR_THR_EMPTY : 0u;
}

static void fake_write(void *self, uint32_t reg, uint8_t value) {
    (void)self;
    if (reg == KDL_UART_THR && wire_len + 1 < sizeof wire) {
        wire[wire_len++] = (char)value;
        wire[wire_len] = '\0';
    }
}

static void reset(void) {
    struct kdl_uart_port p = {fake_read, fake_write, NULL};
    kdl_io_init(&p);
    wire_len = 0;
    wire[0] = '\0';
    kdl_cmd_init();
}

static int seen_argc;
static char seen_args[128];
static void *seen_ctx;

/* echo_command records what it was given and returns its argc as the rc. */
static int echo_command(int argc, char **argv, void *ctx) {
    seen_argc = argc;
    seen_ctx = ctx;
    seen_args[0] = '\0';
    for (int i = 0; i < argc; i++) {
        strcat(seen_args, argv[i]);
        strcat(seen_args, "|");
    }
    return argc;
}

static int failing_command(int argc, char **argv, void *ctx) {
    (void)argc;
    (void)argv;
    (void)ctx;
    return -5;
}

static void help_is_built_in_and_lists_in_order(void) {
    reset();
    KTEST_CHECK(kdl_find_command("help") != NULL);
    KTEST_CHECK(kdl_add_command("threads", "list threads", echo_command, NULL) == KERR_OK);
    KTEST_CHECK(kdl_run_line("help") == 0);
    KTEST_CHECK_STR(wire, "KDL> help\r\n"
                          "command name=help help=\"list the commands\"\r\n"
                          "command name=threads help=\"list threads\"\r\n"
                          "KDL_END rc=0\r\n");
}

static void bad_registrations_are_refused(void) {
    reset();
    KTEST_CHECK(kdl_add_command("", "h", echo_command, NULL) == KERR_INVAL);
    KTEST_CHECK(kdl_add_command(NULL, "h", echo_command, NULL) == KERR_INVAL);
    KTEST_CHECK(kdl_add_command("Threads", "h", echo_command, NULL) == KERR_INVAL);
    KTEST_CHECK(kdl_add_command("two words", "h", echo_command, NULL) == KERR_INVAL);
    KTEST_CHECK(kdl_add_command("abcdefghijklmnopq", "h", echo_command, NULL) == KERR_INVAL); /* 17 */
    KTEST_CHECK(kdl_add_command("abcdefghijklmnop", "h", echo_command, NULL) == KERR_OK);    /* 16 */
    KTEST_CHECK(kdl_add_command("pvr_regs", NULL, echo_command, NULL) == KERR_INVAL);
    KTEST_CHECK(kdl_add_command("pvr_regs", "h", NULL, NULL) == KERR_INVAL);
    KTEST_CHECK(kdl_add_command("help", "mine now", echo_command, NULL) == KERR_EXIST);
    KTEST_CHECK(kdl_find_command("help")->fn != echo_command);
}

/* A full table refuses the next command; help still answers. */
static void a_full_table_refuses(void) {
    static char names[KDL_MAX_COMMANDS][8];
    reset();
    uint32_t added = 1; /* help */
    for (uint32_t i = 0; added < KDL_MAX_COMMANDS; i++, added++) {
        names[i][0] = 'c';
        names[i][1] = (char)('a' + i / 26u);
        names[i][2] = (char)('a' + i % 26u);
        names[i][3] = '\0';
        KTEST_CHECK(kdl_add_command(names[i], "h", echo_command, NULL) == KERR_OK);
    }
    KTEST_CHECK(kdl_add_command("one_more", "h", echo_command, NULL) == KERR_NOSPC);
    KTEST_CHECK(kdl_run_line("help") == 0);
}

static void split_in_place(void) {
    char *argv[4];
    char a[] = "  mem\t0x80000000   64  ";
    KTEST_CHECK(kdl_split(a, argv, 4) == 3);
    KTEST_CHECK_STR(argv[0], "mem");
    KTEST_CHECK_STR(argv[1], "0x80000000");
    KTEST_CHECK_STR(argv[2], "64");
    char b[] = "a b c d";
    KTEST_CHECK(kdl_split(b, argv, 4) == 4);
    char c[] = "a b c d e";
    KTEST_CHECK(kdl_split(c, argv, 4) == KERR_2BIG);
    char d[] = " \t ";
    KTEST_CHECK(kdl_split(d, argv, 4) == 0);
}

static void run_passes_words_and_context_and_frames_the_rc(void) {
    int marker = 0;
    reset();
    kdl_add_command("echo", "h", echo_command, &marker);
    KTEST_CHECK(kdl_run_line("echo  1 two") == 3);
    KTEST_CHECK(seen_argc == 3 && seen_ctx == &marker);
    KTEST_CHECK_STR(seen_args, "echo|1|two|");
    KTEST_CHECK_STR(wire, "KDL> echo  1 two\r\nKDL_END rc=3\r\n");
    wire_len = 0;
    kdl_add_command("fails", "h", failing_command, NULL);
    KTEST_CHECK(kdl_run_line("fails") == -5);
    KTEST_CHECK_STR(wire, "KDL> fails\r\nKDL_END rc=-5\r\n");
}

static void refusals_are_framed_too(void) {
    reset();
    KTEST_CHECK(kdl_run_line("nosuch arg") == KDL_RC_UNKNOWN);
    KTEST_CHECK_STR(wire, "KDL> nosuch arg\r\nerror=unknown-command\r\nKDL_END rc=127\r\n");
    wire_len = 0;
    KTEST_CHECK(kdl_run_line("help 1 2 3 4 5 6 7 8") == KDL_RC_USAGE);
    KTEST_CHECK(strstr(wire, "error=too-many-words\r\nKDL_END rc=2\r\n") != NULL);
    char long_line[KDL_LINE_MAX + 8];
    memset(long_line, 'x', sizeof long_line - 1);
    long_line[sizeof long_line - 1] = '\0';
    wire_len = 0;
    KTEST_CHECK(kdl_run_line(long_line) == KDL_RC_USAGE);
    KTEST_CHECK(strstr(wire, "error=line-too-long") != NULL);
    wire_len = 0;
    wire[0] = '\0';
    KTEST_CHECK(kdl_run_line("   ") == 0);
    KTEST_CHECK(wire_len == 0);
}

int main(void) {
    KTEST_RUN(help_is_built_in_and_lists_in_order);
    KTEST_RUN(bad_registrations_are_refused);
    KTEST_RUN(a_full_table_refuses);
    KTEST_RUN(split_in_place);
    KTEST_RUN(run_passes_words_and_context_and_frames_the_rc);
    KTEST_RUN(refusals_are_framed_too);
    return ktest_failures();
}
