#include "defrag.h"

#include <stdio.h>
#include <string.h>

bool defrag_map_take(struct defrag_map *m, const char *text) {
    unsigned long long blocks = 0;
    unsigned cells = 0;
    const char *digits = strchr(text, '\n');
    if (sscanf(text, "blocks %llu cells %u", &blocks, &cells) != 2 || cells != DEFRAG_CELLS || digits == NULL ||
        strlen(digits + 1) < DEFRAG_CELLS) {
        return false;
    }
    for (uint32_t i = 0; i < DEFRAG_CELLS; i++) {
        char c = digits[1u + i];
        if (c < '0' || c > '9') {
            return false;
        }
        m->level[i] = (uint8_t)(c - '0');
    }
    m->blocks = blocks;
    return true;
}

bool defrag_runs_take(struct defrag_runs *r, const char *text) {
    unsigned long long first = 0, blocks = 0;
    unsigned count = 0, length = 0;
    const char *line = strchr(text, '\n');
    *r = (struct defrag_runs){0};
    if (sscanf(text, "runs %u blocks %llu", &count, &blocks) != 2) {
        return false;
    }
    r->count = count;
    for (; line != NULL && r->kept < DEFRAG_RUNS && sscanf(line + 1, "%llu %u", &first, &length) == 2; line = strchr(line + 1, '\n')) {
        r->run[r->kept].first = first;
        r->run[r->kept++].blocks = length;
    }
    return true;
}

void defrag_mark_runs(struct defrag_map *m, const struct defrag_runs *r, enum defrag_mark mark) {
    for (uint32_t i = 0; m->blocks != 0 && i < r->kept; i++) {
        uint64_t last = r->run[i].first + (r->run[i].blocks != 0 ? r->run[i].blocks - 1u : 0u);
        uint64_t from = r->run[i].first * DEFRAG_CELLS / m->blocks, to = last * DEFRAG_CELLS / m->blocks;
        for (uint64_t c = from; c <= to && c < DEFRAG_CELLS; c++) {
            m->mark[c] = (uint8_t)mark;
        }
    }
}

void defrag_remark(struct defrag_map *m, enum defrag_mark from, enum defrag_mark to) {
    for (uint32_t i = 0; i < DEFRAG_CELLS; i++) {
        if (m->mark[i] == (uint8_t)from) {
            m->mark[i] = (uint8_t)to;
        }
    }
}

bool defrag_worth(const struct defrag_runs *r) {
    return r->count >= 2u;
}

bool defrag_better(const struct defrag_runs *before, const struct defrag_runs *after) {
    return after->count != 0 && after->count < before->count;
}
