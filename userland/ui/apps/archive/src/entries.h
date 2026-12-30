/* entries: what an archive holds, as a bounded list: each entry's name,
 * kind, size, time and, for a link, where it points. Names are kept in one
 * block of text, so a hostile listing can use only so much memory. Pure. */
#ifndef RIO_ARCHIVE_ENTRIES_H
#define RIO_ARCHIVE_ENTRIES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ENTRIES_MAX 20000u            /* entries kept; the rest are only counted ("and N more") */
#define ENTRY_NAME_MAX 1024u          /* bytes of a name, and of a link's target */
#define ENTRIES_TEXT_MAX (8u << 20)   /* bytes of names and targets kept in all */

enum entry_type { ENTRY_FILE = 0, ENTRY_DIR = 1, ENTRY_LINK = 2, ENTRY_OTHER = 3 };

struct entry {
    uint32_t name; /* where its name starts in the text */
    uint32_t link; /* where its target starts; 0: it has none */
    uint64_t size;
    int64_t time;  /* seconds since 1970; 0: not known */
    uint8_t type;  /* enum entry_type */
};

/* One entry as a listing gave it, before it is kept. */
struct entry_fields {
    const char *name;
    const char *link; /* NULL: none */
    uint64_t size;
    int64_t time;
    enum entry_type type;
};

struct entries {
    struct entry *e;
    uint32_t n, held;  /* how many there are, and how many the array has room for */
    uint32_t more;     /* entries past the bounds: counted, not kept */
    uint64_t unpacked; /* every entry's size added up, the uncounted ones too; stops at the largest number */
    char *text;        /* the names and targets, each ended by a 0; the first byte is an empty text */
    size_t used, room;
};

void entries_init(struct entries *list);
void entries_free(struct entries *list);

/* One more entry. True when it was kept. False when it was only counted
 * (the list or its text is full, or there is no memory) or refused (no
 * name, or a name or target of ENTRY_NAME_MAX bytes or more): a refused
 * entry changes nothing. */
bool entries_add(struct entries *list, const struct entry_fields *fields);

/* Entry i's name, and its link's target ("" when it has none, or for an i past the end). */
const char *entries_name(const struct entries *list, uint32_t i);
const char *entries_link(const struct entries *list, uint32_t i);

/* How many entries the archive holds, the uncounted ones too. */
uint64_t entries_total(const struct entries *list);

#endif
