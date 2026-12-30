/* soundin — see soundin.h. */
#include "soundin.h"

#include <stdbool.h>
#include <stdio.h>

/* A small text file read whole into `text`; false when it is not there or too long. */
static bool read_small_file(const char *path, char *text, size_t room) {
    FILE *f = fopen(path, "r");
    size_t n = f != NULL ? fread(text, 1, room - 1u, f) : 0;
    bool whole = f != NULL && feof(f);
    if (f != NULL) {
        fclose(f);
    }
    text[n] = '\0';
    return whole;
}

uint32_t soundin_list(struct usbin *out, uint32_t max, uint32_t *chosen) {
    char kernel[2048], choice[32];
    uint32_t n = usbin_list(read_small_file(USBIN_LIST, kernel, sizeof kernel) ? kernel : NULL, out, max);
    *chosen = usbin_chosen(out, n, read_small_file(USBIN_CHOICE, choice, sizeof choice) ? choice : NULL);
    return n;
}
