/* kdl_cmd — KDL's command registry, parser and dispatcher (kdl_cmd.h, K3.4). */
#include "core/kdl_cmd.h"

#include <stdbool.h>
#include <stddef.h>

#include "core/errno.h"
#include "core/kdl_io.h"

static struct kdl_command table[KDL_MAX_COMMANDS];
static uint32_t count;

/* same_text compares two NUL-terminated strings for equality. */
static bool same_text(const char *a, const char *b) {
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

/* valid_name: 1..KDL_NAME_MAX bytes of [a-z0-9_]. */
static bool valid_name(const char *name) {
    uint32_t n = 0;
    for (; name != NULL && name[n] != '\0'; n++) {
        char c = name[n];
        bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok || n >= KDL_NAME_MAX) {
            return false;
        }
    }
    return n > 0;
}

/* put_number writes a non-negative or negative decimal through kdl_io. */
static void put_number(int v) {
    char buf[12];
    uint32_t i = sizeof buf;
    unsigned int u = v < 0 ? 0u - (unsigned int)v : (unsigned int)v;
    buf[--i] = '\0';
    do {
        buf[--i] = (char)('0' + u % 10u);
        u /= 10u;
    } while (u != 0u);
    if (v < 0) {
        buf[--i] = '-';
    }
    kdl_io_puts(&buf[i]);
}

/* help_command lists every command as one key=value record per line. */
static int help_command(int argc, char **argv, void *ctx) {
    (void)argc;
    (void)argv;
    (void)ctx;
    for (uint32_t i = 0; i < count; i++) {
        kdl_io_puts("command name=");
        kdl_io_puts(table[i].name);
        kdl_io_puts(" help=\"");
        kdl_io_puts(table[i].help);
        kdl_io_puts("\"\n");
    }
    return 0;
}

void kdl_cmd_init(void) {
    count = 0;
    (void)kdl_add_command("help", "list the commands", help_command, NULL);
}

int kdl_add_command(const char *name, const char *help, kdl_fn fn, void *ctx) {
    if (!valid_name(name) || help == NULL || fn == NULL) {
        return KERR_INVAL;
    }
    if (kdl_find_command(name) != NULL) {
        return KERR_EXIST;
    }
    if (count == KDL_MAX_COMMANDS) {
        return KERR_NOSPC;
    }
    table[count++] = (struct kdl_command){name, help, fn, ctx};
    return KERR_OK;
}

const struct kdl_command *kdl_find_command(const char *name) {
    for (uint32_t i = 0; name != NULL && i < count; i++) {
        if (same_text(table[i].name, name)) {
            return &table[i];
        }
    }
    return NULL;
}

/* is_blank: the separators between words. */
static bool is_blank(char c) {
    return c == ' ' || c == '\t';
}

int kdl_split(char *line, char **argv, uint32_t max) {
    uint32_t n = 0;
    char *p = line;
    while (p != NULL && *p != '\0') {
        while (is_blank(*p)) {
            *p++ = '\0';
        }
        if (*p == '\0') {
            break;
        }
        if (n == max) {
            return KERR_2BIG;
        }
        argv[n++] = p;
        while (*p != '\0' && !is_blank(*p)) {
            p++;
        }
    }
    return (int)n;
}

/* frame_end closes a command's output and hands its rc back. */
static int frame_end(int rc) {
    kdl_io_puts("KDL_END rc=");
    put_number(rc);
    kdl_io_puts("\n");
    return rc;
}

/* copy_line copies line into buf; false when it does not fit. */
static bool copy_line(const char *line, char *buf) {
    uint32_t i = 0;
    for (; line[i] != '\0'; i++) {
        if (i + 1u >= KDL_LINE_MAX) {
            return false;
        }
        buf[i] = line[i];
    }
    buf[i] = '\0';
    return true;
}

int kdl_run_line(const char *line) {
    char buf[KDL_LINE_MAX];
    char *argv[KDL_MAX_ARGS];
    if (line == NULL || !copy_line(line, buf)) {
        kdl_io_puts("KDL> (line too long)\nerror=line-too-long\n");
        return frame_end(KDL_RC_USAGE);
    }
    int argc = kdl_split(buf, argv, KDL_MAX_ARGS);
    if (argc == 0) {
        return 0;
    }
    kdl_io_puts("KDL> ");
    kdl_io_puts(line);
    kdl_io_puts("\n");
    if (argc < 0) {
        kdl_io_puts("error=too-many-words\n");
        return frame_end(KDL_RC_USAGE);
    }
    const struct kdl_command *c = kdl_find_command(argv[0]);
    if (c == NULL) {
        kdl_io_puts("error=unknown-command\n");
        return frame_end(KDL_RC_UNKNOWN);
    }
    return frame_end(c->fn(argc, argv, c->ctx));
}
