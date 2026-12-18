/* kdl_cmd — KDL's command registry, parser and dispatcher (plan K3.4).
 *
 * **Registered at init, never allocated.** `kdl_add_command` stores a
 * pointer to a static table entry: name, one-line help, handler, context.
 * The table is fixed (KDL_MAX_COMMANDS) because KDL runs when the kernel is
 * broken, and an allocator may be what broke. Names and help must be string
 * literals (or otherwise live for the boot): they are not copied.
 *
 * **Names** are 1..KDL_NAME_MAX bytes of [a-z0-9_]: what a host tool can
 * type and match without quoting. Duplicates are refused, so a driver cannot
 * silently replace a core command.
 *
 * **A line** is split in place on spaces and tabs into at most KDL_MAX_ARGS
 * words; no quoting, by design (KDL's arguments are ids, addresses and
 * flags). More words than that is refused, not truncated: a command run with
 * half its arguments is worse than one not run.
 *
 * **Output** goes through kdl_io (polled, K3.1) in the machine-readable
 * frame of the plan (K3.8): "KDL> <line>", the handler's records, then
 * "KDL_END rc=<n>". An unknown command answers rc 127, a refused line rc 2.
 *
 * Pure (no arch/ include), host-tested in kdl_cmd_test. Callers hold the
 * kernel lock or run with every other hart parked (K3.3).
 */
#ifndef MINIKERN_CORE_KDL_CMD_H
#define MINIKERN_CORE_KDL_CMD_H

#include <stdint.h>

#define KDL_MAX_COMMANDS 64u
#define KDL_NAME_MAX 16u
#define KDL_MAX_ARGS 8u
#define KDL_LINE_MAX 128u

#define KDL_RC_USAGE 2       /* the line was refused: too many words, or too long */
#define KDL_RC_UNKNOWN 127   /* no command of that name, as a shell says */

/* A handler: argv[0] is the command's own name; returns the rc to frame. */
typedef int (*kdl_fn)(int argc, char **argv, void *ctx);

struct kdl_command {
    const char *name;
    const char *help;
    kdl_fn fn;
    void *ctx;
};

/* Empties the table and registers the built-in `help`. */
void kdl_cmd_init(void);

/* KERR_OK, KERR_INVAL (bad name, NULL help or fn), KERR_EXIST (the name is
 * taken) or KERR_NOSPC (the table is full). */
int kdl_add_command(const char *name, const char *help, kdl_fn fn, void *ctx);

/* The command called name, or NULL. */
const struct kdl_command *kdl_find_command(const char *name);

/* Splits line in place into argv (at most max words). Returns the count, or
 * KERR_2BIG when there are more words than max. */
int kdl_split(char *line, char **argv, uint32_t max);

/* Runs one line in the KDL frame and returns its rc. An empty line prints
 * nothing and returns 0. */
int kdl_run_line(const char *line);

#endif
