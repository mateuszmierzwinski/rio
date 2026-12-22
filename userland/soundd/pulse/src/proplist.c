/* proplist — property lists (plan E3.4): keys and values, text or bytes, in
 * an array kept in insertion order. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <pulse/proplist.h>

#define PROPLIST_VALUE_MAX (64u * 1024u)

struct property {
    char *key;
    void *value;
    size_t bytes;
};

struct pa_proplist {
    struct property *items;
    unsigned count, cap;
};

pa_proplist *pa_proplist_new(void) { return calloc(1, sizeof(pa_proplist)); }

void pa_proplist_clear(pa_proplist *p) {
    for (unsigned i = 0; p != NULL && i < p->count; i++) {
        free(p->items[i].key);
        free(p->items[i].value);
    }
    if (p != NULL) {
        p->count = 0;
    }
}

void pa_proplist_free(pa_proplist *p) {
    pa_proplist_clear(p);
    if (p != NULL) {
        free(p->items);
        free(p);
    }
}

/* A key is printable ASCII, not empty, at most 255 bytes. */
int pa_proplist_key_valid(const char *key) {
    size_t n = key != NULL ? strlen(key) : 0u;
    if (n == 0 || n > 255u) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        if (key[i] < 0x20 || key[i] > 0x7e) {
            return 0;
        }
    }
    return 1;
}

static struct property *find(const pa_proplist *p, const char *key) {
    for (unsigned i = 0; p != NULL && key != NULL && i < p->count; i++) {
        if (strcmp(p->items[i].key, key) == 0) {
            return &p->items[i];
        }
    }
    return NULL;
}

/* The key's entry, made if it is new; NULL when out of memory. */
static struct property *slot_for(pa_proplist *p, const char *key) {
    struct property *at = find(p, key), *grown;
    if (at != NULL) {
        return at;
    }
    if (p->count == p->cap) {
        unsigned cap = p->cap == 0 ? 8u : p->cap * 2u;
        grown = realloc(p->items, cap * sizeof *grown);
        if (grown == NULL) {
            return NULL;
        }
        p->items = grown, p->cap = cap;
    }
    at = &p->items[p->count];
    *at = (struct property){.key = strdup(key)};
    if (at->key == NULL) {
        return NULL;
    }
    p->count++;
    return at;
}

int pa_proplist_set(pa_proplist *p, const char *key, const void *data, size_t nbytes) {
    struct property *at;
    void *copy;
    if (p == NULL || !pa_proplist_key_valid(key) || (data == NULL && nbytes != 0) || nbytes > PROPLIST_VALUE_MAX) {
        return -1;
    }
    copy = malloc(nbytes != 0 ? nbytes : 1u);
    at = copy != NULL ? slot_for(p, key) : NULL;
    if (at == NULL) {
        free(copy);
        return -1;
    }
    if (nbytes != 0) {
        memcpy(copy, data, nbytes);
    }
    free(at->value);
    at->value = copy, at->bytes = nbytes;
    return 0;
}

int pa_proplist_sets(pa_proplist *p, const char *key, const char *value) {
    return value == NULL ? -1 : pa_proplist_set(p, key, value, strlen(value) + 1u);
}

int pa_proplist_setp(pa_proplist *p, const char *pair) {
    const char *eq = pair != NULL ? strchr(pair, '=') : NULL;
    char key[256];
    if (eq == NULL || (size_t)(eq - pair) >= sizeof key) {
        return -1;
    }
    memcpy(key, pair, (size_t)(eq - pair));
    key[eq - pair] = '\0';
    return pa_proplist_sets(p, key, eq + 1);
}

int pa_proplist_setf(pa_proplist *p, const char *key, const char *format, ...) {
    char value[1024];
    va_list ap;
    int n;
    va_start(ap, format);
    n = vsnprintf(value, sizeof value, format, ap);
    va_end(ap);
    return n < 0 ? -1 : pa_proplist_sets(p, key, value);
}

/* Text: ends in its only NUL. */
static int is_text(const struct property *at) {
    return at->bytes > 0 && ((const char *)at->value)[at->bytes - 1u] == '\0' &&
           memchr(at->value, '\0', at->bytes) == (const char *)at->value + at->bytes - 1u;
}

const char *pa_proplist_gets(const pa_proplist *p, const char *key) {
    const struct property *at = find(p, key);
    return at != NULL && is_text(at) ? at->value : NULL;
}

int pa_proplist_get(const pa_proplist *p, const char *key, const void **data, size_t *nbytes) {
    const struct property *at = find(p, key);
    if (at == NULL || data == NULL || nbytes == NULL) {
        return -1;
    }
    *data = at->value, *nbytes = at->bytes;
    return 0;
}

int pa_proplist_unset(pa_proplist *p, const char *key) {
    struct property *at = find(p, key);
    if (at == NULL) {
        return -2;
    }
    free(at->key);
    free(at->value);
    *at = p->items[--p->count];
    return 0;
}

void pa_proplist_update(pa_proplist *p, pa_update_mode_t mode, const pa_proplist *other) {
    if (p == NULL || other == NULL) {
        return;
    }
    if (mode == PA_UPDATE_SET) {
        pa_proplist_clear(p);
    }
    for (unsigned i = 0; i < other->count; i++) {
        const struct property *at = &other->items[i];
        if (mode != PA_UPDATE_MERGE || find(p, at->key) == NULL) {
            pa_proplist_set(p, at->key, at->value, at->bytes);
        }
    }
}

int pa_proplist_contains(const pa_proplist *p, const char *key) { return find(p, key) != NULL; }

pa_proplist *pa_proplist_copy(const pa_proplist *p) {
    pa_proplist *c = pa_proplist_new();
    pa_proplist_update(c, PA_UPDATE_REPLACE, p);
    return c;
}

unsigned pa_proplist_size(const pa_proplist *p) { return p != NULL ? p->count : 0u; }

int pa_proplist_isempty(const pa_proplist *p) { return pa_proplist_size(p) == 0; }

/* *state counts the keys handed out so far (as a pointer-sized number). */
const char *pa_proplist_iterate(const pa_proplist *p, void **state) {
    size_t at = (size_t)(uintptr_t)*state;
    if (p == NULL || at >= p->count) {
        return NULL;
    }
    *state = (void *)(uintptr_t)(at + 1u);
    return p->items[at].key;
}
