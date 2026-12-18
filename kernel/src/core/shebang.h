/* shebang — a script names the program that runs it: `#!/path [arg]`.
 *
 * Linux's `binfmt_script`, as a pure parser: `execve` of a file that starts
 * with `#!` runs the interpreter named on that line instead, with the script
 * as its argument. The kernel's side (sys_proc.c) rewrites the argument list
 * to `interp [arg] script argv[1..]` and loads the interpreter; this reads
 * the line and refuses what is not one.
 *
 * The rules, Linux's where they matter to a script:
 *   - the line is the bytes after `#!` up to the first newline, within the
 *     file's first SHEBANG_LINE_MAX bytes (a line that does not end inside
 *     them is refused, as Linux since 5.0); a file that ends first is a
 *     line too;
 *   - blanks (space, tab) before the interpreter are skipped; it runs to the
 *     next blank or the end of the line;
 *   - **everything after it, blanks trimmed at both ends, is one argument**
 *     (`#!/bin/sh -e -x` passes "-e -x" as one word, exactly as Linux does);
 *   - a NUL byte in the line is refused.
 *
 * Deviation: the interpreter must be an **absolute** path. Linux resolves a
 * relative one against the caller's directory, which makes what runs depend
 * on where it was started from; nothing here needs that. Pure: host-tested
 * (`test/shebang_test.c`, `test/cve/shebang_cve_test.c`). */
#ifndef MINIKERN_CORE_SHEBANG_H
#define MINIKERN_CORE_SHEBANG_H

#include <stdbool.h>
#include <stdint.h>

#define SHEBANG_LINE_MAX 256u /* Linux's BINPRM_BUF_SIZE */
#define SHEBANG_PATH_MAX 128u /* as `execve`'s own path and argument strings */

struct shebang {
    char interp[SHEBANG_PATH_MAX];
    char arg[SHEBANG_PATH_MAX];
    bool has_arg;
};

/* Whether `image` starts with `#!`. */
bool shebang_is_script(const uint8_t *image, uint32_t size);

/* The interpreter line of a script: KERR_OK; KERR_NOEXEC when the line is
 * not one this runs (no `#!`, unterminated within SHEBANG_LINE_MAX, a NUL,
 * no interpreter, a relative one); KERR_NAMETOOLONG when the interpreter or
 * its argument does not fit SHEBANG_PATH_MAX. `out` is written only on
 * KERR_OK. */
int shebang_parse(const uint8_t *image, uint32_t size, struct shebang *out);

#endif /* MINIKERN_CORE_SHEBANG_H */
