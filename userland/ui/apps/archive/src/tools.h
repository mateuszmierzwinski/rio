/* tools: the programs rio-archive runs to do its work, and where they are.
 * It links no archive library: libarchive's bsdtar lists, extracts and
 * makes archives, its bsdcat unpacks a single packed file. Each is run by
 * itself with its words as an array, never through a shell. Pure. */
#ifndef RIO_ARCHIVE_TOOLS_H
#define RIO_ARCHIVE_TOOLS_H

#define TOOLS_BSDTAR "/usr/bin/bsdtar"
#define TOOLS_BSDCAT "/usr/bin/bsdcat"
#define TOOLS_BSDTAR_ENV "RIO_BSDTAR" /* another bsdtar, for the tests */
#define TOOLS_BSDCAT_ENV "RIO_BSDCAT"
#define TOOLS_FILES "/usr/bin/rio-files" /* its chooser asks for files and folders */

/* The tool to run: `override` (what the environment variable holds) when it
 * is a path from the root, else `builtin`. A NULL, empty or relative
 * override is not used: a tool is never looked for along PATH. */
const char *tools_path(const char *override, const char *builtin);

#endif
