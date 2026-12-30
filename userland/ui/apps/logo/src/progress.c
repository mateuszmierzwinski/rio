#define _GNU_SOURCE
#include "progress.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define HEADER "rio-logo stars 1\n"

bool progress_path(const char *home, char *path, size_t room) {
    int n = home != NULL && home[0] == '/' ? snprintf(path, room, "%s/.config/rio/logo/progress", home) : -1;
    return n > 0 && (size_t)n < room;
}

/* A number of at most three digits at `*at`, which is moved past it. False for anything else. */
static bool small_number(const char **at, const char *end, uint32_t *value) {
    uint32_t digits = 0;
    *value = 0;
    while (*at < end && **at >= '0' && **at <= '9' && digits < 4u) {
        *value = *value * 10u + (uint32_t)(**at - '0');
        (*at)++, digits++;
    }
    return digits >= 1u && digits <= 3u;
}

/* One line, "lesson stars": taken when it is exactly that and both numbers are in their bounds. */
static void parse_line(struct progress *p, const char *line, const char *end) {
    uint32_t lesson, stars;
    if (!small_number(&line, end, &lesson) || line >= end || *line != ' ') {
        return;
    }
    line++;
    if (!small_number(&line, end, &stars) || line != end) {
        return;
    }
    if (lesson < LESSONS_MAX && stars <= PROGRESS_STARS) {
        p->stars[lesson] = (uint8_t)stars;
    }
}

void progress_parse(struct progress *p, const char *text, size_t n) {
    const char *end = text + (n > PROGRESS_BYTES ? PROGRESS_BYTES : n), *line = text;
    memset(p, 0, sizeof *p);
    if (n < strlen(HEADER) || memcmp(text, HEADER, strlen(HEADER)) != 0) {
        return;
    }
    for (line += strlen(HEADER); line < end;) {
        const char *stop = memchr(line, '\n', (size_t)(end - line));
        if (stop == NULL) {
            break; /* a last line with no end may have been cut: not taken */
        }
        parse_line(p, line, stop);
        line = stop + 1;
    }
}

size_t progress_format(const struct progress *p, char *out, size_t room) {
    size_t n = strlen(HEADER);
    if (room < n + 1u) {
        return 0;
    }
    memcpy(out, HEADER, n + 1u);
    for (uint32_t i = 0; i < LESSONS_MAX; i++) {
        int more = p->stars[i] > 0 ? snprintf(out + n, room - n, "%u %u\n", (unsigned)i, (unsigned)p->stars[i]) : 0;
        if (more < 0 || (size_t)more >= room - n) {
            return 0;
        }
        n += (size_t)more;
    }
    return n;
}

bool progress_earn(struct progress *p, uint32_t lesson, uint32_t stars) {
    stars = stars > PROGRESS_STARS ? PROGRESS_STARS : stars;
    if (lesson >= LESSONS_MAX || stars <= p->stars[lesson]) {
        return false;
    }
    p->stars[lesson] = (uint8_t)stars;
    return true;
}

uint32_t progress_total(const struct progress *p) {
    uint32_t total = 0;
    for (uint32_t i = 0; i < LESSONS_MAX; i++) {
        total += p->stars[i] <= PROGRESS_STARS ? p->stars[i] : 0u;
    }
    return total;
}

bool progress_load(const char *path, struct progress *p) {
    char text[PROGRESS_BYTES];
    struct stat st;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    ssize_t n = fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode) ? read(fd, text, sizeof text) : -1;
    memset(p, 0, sizeof *p);
    if (fd >= 0) {
        close(fd);
    }
    if (n < 0) {
        return false;
    }
    progress_parse(p, text, (size_t)n);
    return true;
}

/* Every folder on the way to the file made, when it is not there. */
static void make_folders(const char *path) {
    char folder[PROGRESS_PATH];
    size_t n = strlen(path);
    if (n >= sizeof folder) {
        return;
    }
    memcpy(folder, path, n + 1u);
    for (char *at = folder + 1; *at != '\0'; at++) {
        if (*at == '/') {
            *at = '\0';
            (void)mkdir(folder, 0700);
            *at = '/';
        }
    }
}

bool progress_save(const char *path, const struct progress *p) {
    char text[PROGRESS_BYTES], beside[PROGRESS_PATH + 16u];
    size_t n = progress_format(p, text, sizeof text);
    int fd, failed;
    if (n == 0 || snprintf(beside, sizeof beside, "%s.new", path) >= (int)sizeof beside) {
        errno = ENAMETOOLONG;
        return false;
    }
    make_folders(path);
    (void)unlink(beside);
    fd = open(beside, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd >= 0 && write(fd, text, n) == (ssize_t)n && close(fd) == 0 && rename(beside, path) == 0) {
        return true;
    }
    failed = errno;
    if (fd >= 0) {
        (void)unlink(beside);
    }
    errno = failed;
    return false;
}
