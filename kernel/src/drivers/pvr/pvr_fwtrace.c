/* pvr_fwtrace — see pvr_fwtrace.h. */
#include "drivers/pvr/pvr_fwtrace.h"

#include <stddef.h>

#include "lib/kfmt.h"
#include "pvr_rogue_fwif_sf.h"

#define HEAD 3u /* the id and the time */
#define VALUES_MAX 15u

void pvr_fwtrace_open(struct pvr_fwtrace *t, const volatile void *words, uint32_t pointer) {
    *t = (struct pvr_fwtrace){.words = words, .start = pointer % PVR_FWTRACE_WORDS};
}

static uint32_t word(const struct pvr_fwtrace *t, uint32_t i) {
    return t->at + i >= PVR_FWTRACE_WORDS ? 0 : t->words[(t->start + t->at + i) % PVR_FWTRACE_WORDS];
}

/* The text of an id, or NULL; the table's first and last are no messages. */
static const char *text_of(uint32_t id) {
    for (uint32_t i = 1; ROGUE_FW_LOG_VALIDID(id) && i + 1u < sizeof stid_fmts / sizeof stid_fmts[0]; i++) {
        if (stid_fmts[i].id == id) {
            return stid_fmts[i].name;
        }
    }
    return NULL;
}

/* Every conversion in the texts takes 32 bits (pvr_fwtrace_test). */
static uint32_t print(const struct pvr_fwtrace *t, const char *text, char *out, uint32_t room) {
    uint64_t time = ((uint64_t)word(t, 1) << 32 | word(t, 2));
    uint32_t v[VALUES_MAX], len, n = ROGUE_FW_SF_PARAMNUM(word(t, 0));
    for (uint32_t i = 0; i < VALUES_MAX; i++) {
        v[i] = i < n ? word(t, HEAD + i) : 0;
    }
    time = (time & ~ROGUE_FWT_TIMESTAMP_TIME_CLRMSK) >> ROGUE_FWT_TIMESTAMP_TIME_SHIFT;
    len = (uint32_t)kfmt_snprintf(out, room - 1u, "[%llu] : ", (unsigned long long)time);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wformat-nonliteral"
#pragma clang diagnostic ignored "-Wformat-security"
    len += (uint32_t)kfmt_snprintf(out + len, room - 1u - len, text, v[0], v[1], v[2], v[3], v[4], v[5], v[6],
                                   v[7], v[8], v[9], v[10], v[11], v[12], v[13], v[14]);
#pragma clang diagnostic pop
    len = len < room - 2u ? len : room - 2u;
    out[len] = '\n';
    out[len + 1u] = '\0';
    return len + 1u;
}

uint32_t pvr_fwtrace_next(struct pvr_fwtrace *t, char *out, uint32_t room) {
    for (; t->at < PVR_FWTRACE_WORDS; t->at++) {
        const char *text = text_of(word(t, 0));
        if (text != NULL) {
            uint32_t len = print(t, text, out, room);
            t->at += HEAD + ROGUE_FW_SF_PARAMNUM(word(t, 0));
            return len;
        }
    }
    return 0;
}

/* A string of the firmware's: cut to its place, and printable. */
static void copy_text(char *to, const volatile char *from, uint32_t room) {
    uint32_t i = 0;
    for (; i + 1u < room && from[i] != '\0'; i++) {
        to[i] = from[i] >= ' ' && from[i] <= '~' ? from[i] : '?';
    }
    to[i] = '\0';
}

bool pvr_fwtrace_assert(const volatile struct rogue_fwif_tracebuf_space *s, char *out, uint32_t room) {
    char info[ROGUE_FW_TRACE_BUFFER_ASSERT_SIZE], path[ROGUE_FW_TRACE_BUFFER_ASSERT_SIZE];
    if (s->assert_buf.info[0] == '\0' && s->assert_buf.path[0] == '\0') {
        return false;
    }
    copy_text(info, s->assert_buf.info, sizeof info);
    copy_text(path, s->assert_buf.path, sizeof path);
    (void)kfmt_snprintf(out, room, "ASSERTION %s failed at %s:%u\n", info, path, s->assert_buf.line_num);
    return true;
}
