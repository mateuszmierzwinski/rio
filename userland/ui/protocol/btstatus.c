#include "btstatus.h"

#include <stdio.h>
#include <string.h>

#define LINE_MAX 160u /* a status line longer than this is not one of ours */

/* `from` copied into `to` (room bytes) up to its end or the line's, cut to fit; control characters become spaces. */
static void copy_words(char *to, size_t room, const char *from, size_t n) {
    size_t kept = n < room - 1u ? n : room - 1u;
    for (size_t i = 0; i < kept; i++) {
        to[i] = (unsigned char)from[i] < 0x20u ? ' ' : from[i];
    }
    to[kept] = '\0';
}

/* Whether these 17 characters are an address: pairs of hex digits with colons between. */
static bool is_address(const char *a, size_t n) {
    if (n != BTSTATUS_ADDRESS - 1u) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        bool colon_place = i % 3u == 2u;
        if (colon_place ? a[i] != ':' : strchr("0123456789abcdef", a[i]) == NULL || a[i] == '\0') {
            return false;
        }
    }
    return true;
}

/* "device <address> <random> <kind> <signal> <flags> <name...>": taken into the list when it holds together. */
static void take_device(struct btstatus *s, const char *rest, size_t n) {
    struct btstatus_device *d = &s->device[s->count];
    int random = 0, kind = 0, signal = 0, connected = 0, used = 0;
    char line[LINE_MAX + 1u];
    if (s->count == BTSTATUS_DEVICES || n < BTSTATUS_ADDRESS || !is_address(rest, BTSTATUS_ADDRESS - 1u) || rest[BTSTATUS_ADDRESS - 1u] != ' ') {
        return;
    }
    copy_words(line, sizeof line, rest + BTSTATUS_ADDRESS, n - BTSTATUS_ADDRESS);
    if (sscanf(line, "%d %d %d %d %n", &random, &kind, &signal, &connected, &used) != 4 || used == 0 || line[used] == '\0') {
        return;
    }
    memcpy(d->address, rest, BTSTATUS_ADDRESS - 1u);
    d->address[BTSTATUS_ADDRESS - 1u] = '\0';
    copy_words(d->name, sizeof d->name, line + used, strlen(line + used));
    d->connected = (connected & 1) != 0, d->paired = (connected & 2) != 0; /* the fifth number's first two bits */
    s->count++;
}

/* One line of the file: its first word says what the rest is. */
static void take_line(struct btstatus *s, const char *line, size_t n) {
    static const struct {
        const char *word;
        int what;
    } kinds[] = {{"present ", 0}, {"enabled ", 1}, {"address ", 2}, {"note ", 3}, {"device ", 4}, {"searching ", 5}};
    for (size_t k = 0; k < sizeof kinds / sizeof kinds[0]; k++) {
        size_t w = strlen(kinds[k].word);
        const char *rest = line + w;
        if (n <= w || strncmp(line, kinds[k].word, w) != 0) {
            continue;
        }
        switch (kinds[k].what) {
        case 0: s->present = n == w + 1u && rest[0] == '1'; break;
        case 1: s->enabled = n == w + 1u && rest[0] == '1'; break;
        case 2: if (is_address(rest, n - w)) { copy_words(s->address, sizeof s->address, rest, n - w); } break;
        case 3: copy_words(s->note, sizeof s->note, rest, n - w); break;
        case 5: s->searching = n == w + 1u && rest[0] == '1'; break;
        default: take_device(s, rest, n - w); break;
        }
        return;
    }
}

bool btstatus_parse(const char *text, struct btstatus *out) {
    *out = (struct btstatus){0};
    while (text != NULL && *text != '\0') {
        const char *end = strchr(text, '\n');
        size_t n = end != NULL ? (size_t)(end - text) : strlen(text);
        if (n <= LINE_MAX) {
            take_line(out, text, n);
        }
        text += n + (end != NULL ? 1u : 0u);
    }
    return out->present;
}

bool btstatus_tell(const char *dir, char who, uint32_t serial, const char *command) {
    char part[128], whole[128];
    FILE *f;
    if (snprintf(part, sizeof part, "%s/.%c%u", dir, who, (unsigned)serial) >= (int)sizeof part ||
        snprintf(whole, sizeof whole, "%s/%c%08u", dir, who, (unsigned)serial) >= (int)sizeof whole) {
        return false;
    }
    f = fopen(part, "w");
    if (f == NULL) {
        return false;
    }
    if (fputs(command, f) < 0) {
        fclose(f);
        return false;
    }
    return fclose(f) == 0 && rename(part, whole) == 0;
}
