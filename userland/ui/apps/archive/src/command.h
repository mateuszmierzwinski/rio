/* command: the words rio-archive runs bsdtar and bsdcat with, built as an
 * array and never as one line for a shell. Pure: nothing is run here.
 *
 *   list     bsdtar -cf - --format=mtree --options=!all,type,size,time,link @ARCHIVE
 *   names    bsdtar -tf ARCHIVE
 *   extract  bsdtar -xf ARCHIVE -C FOLDER --no-same-owner --no-same-permissions -v
 *                   [-k] [--exclude ^NAME$]... [-- ./NAME...]
 *   create   bsdtar -a -cf OUT -C PARENT -v -- NAME...
 *   unpack   bsdcat FILE
 *
 * -P is never among them. A path that is not from the root gets "./" put
 * before it, so that no path can be read as an option or as "-" (standard
 * input); a name to pack that begins with "-" or "@" gets the same. Names
 * to extract or to leave out go through pattern.h. -v makes bsdtar say each
 * entry on its standard error ("x name", "a name"), which is counted. */
#ifndef RIO_ARCHIVE_COMMAND_H
#define RIO_ARCHIVE_COMMAND_H

#include <stdbool.h>
#include <stddef.h>

#define COMMAND_WORDS_MAX 2048u          /* words of one command, the NULL after them included */
#define COMMAND_BYTES_MAX (128u * 1024u) /* and their bytes in all: well under what a program may be started with */

struct command {
    char **word; /* the words, each its own memory, and a NULL after the last */
    size_t words;
    size_t bytes;
    bool failed; /* a word did not fit, or there was no memory: the command is not to be run */
};

/* What to extract, from where, to where. */
struct command_extract {
    const char *archive;
    const char *folder;
    bool keep;                /* -k: a file that is there already is left as it is */
    const char *const *only;  /* entry names to extract, with what is in them; none: everything */
    size_t onlys;
    const char *const *leave; /* entry names left out, each exactly */
    size_t leaves;
};

void command_init(struct command *c);
void command_free(struct command *c);

/* One more word. False, and the command failed for good, past either bound or without memory. */
bool command_add(struct command *c, const char *text);

/* `path` as a word no tool can read as an option: itself when it starts at
 * the root, else with "./" before it. False for an empty path or too little room. */
bool command_path_word(const char *path, char *out, size_t room);

/* Each builds one command from nothing (the command is initialised here).
 * False when it could not be built: free it, do not run it. */
bool command_list(struct command *c, const char *tool, const char *archive);
bool command_names(struct command *c, const char *tool, const char *archive);
bool command_extract(struct command *c, const char *tool, const struct command_extract *what);
bool command_create(struct command *c, const char *tool, const char *out, const char *parent, const char *const *names,
                    size_t count);
bool command_unpack(struct command *c, const char *tool, const char *file);

#endif
