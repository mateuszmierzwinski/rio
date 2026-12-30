#include "endings.h"

static size_t count_lf(const char *text, size_t n) {
    size_t count = 0;
    for (size_t i = 0; i < n; i++) {
        count += text[i] == '\n' ? 1u : 0u;
    }
    return count;
}

static size_t count_crlf(const char *text, size_t n) {
    size_t count = 0;
    for (size_t i = 1; i < n; i++) {
        count += text[i] == '\n' && text[i - 1u] == '\r' ? 1u : 0u;
    }
    return count;
}

enum endings endings_detect(const char *text, size_t n) {
    size_t crlf = count_crlf(text, n);
    return crlf > count_lf(text, n) - crlf ? ENDINGS_CRLF : ENDINGS_LF;
}

size_t endings_to_lf(char *text, size_t n) {
    size_t kept = 0;
    for (size_t i = 0; i < n; i++) {
        if (text[i] != '\r' || i + 1u >= n || text[i + 1u] != '\n') {
            text[kept++] = text[i];
        }
    }
    return kept;
}

size_t endings_crlf_size(const char *text, size_t n) {
    return n + count_lf(text, n);
}

size_t endings_from_lf(const char *text, size_t n, char *out) {
    size_t written = 0;
    for (size_t i = 0; i < n; i++) {
        if (text[i] == '\n') {
            out[written++] = '\r';
        }
        out[written++] = text[i];
    }
    return written;
}

const char *endings_name(enum endings e) {
    return e == ENDINGS_CRLF ? "CRLF" : "LF";
}
