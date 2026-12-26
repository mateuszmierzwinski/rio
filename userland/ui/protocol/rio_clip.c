/* rio-clip — the desktop's clipboard from a shell.
 *   rio-clip get          prints the text there
 *   rio-clip put [text]   puts the words, or what standard input holds
 * Exit 0; 1 when the clipboard cannot be reached, 2 for a wrong call. */
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "clipboard.h"

static char text[CLIPBOARD_BYTES];

static struct clipboard_area *the_clipboard(void) {
    int fd = open(CLIPBOARD_DEVICE, O_RDWR | O_CLOEXEC);
    void *p = fd >= 0 ? mmap(NULL, CLIPBOARD_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
    if (fd >= 0) {
        close(fd);
    }
    return p == MAP_FAILED ? NULL : p;
}

/* The words after `put` with a space between, or standard input whole. */
static uint32_t what_to_put(int argc, char **argv) {
    uint32_t n = 0;
    for (int i = 2; i < argc; i++) {
        n += (uint32_t)snprintf(text + n, sizeof text - n, "%s%s", i > 2 ? " " : "", argv[i]);
        n = n < sizeof text ? n : (uint32_t)sizeof text - 1u;
    }
    while (argc == 2 && n < sizeof text) {
        ssize_t got = read(0, text + n, sizeof text - n);
        if (got <= 0) {
            break;
        }
        n += (uint32_t)got;
    }
    return n;
}

int main(int argc, char **argv) {
    struct clipboard_area *a = the_clipboard();
    bool get = argc == 2 && strcmp(argv[1], "get") == 0, put = argc >= 2 && strcmp(argv[1], "put") == 0;
    if (!get && !put) {
        fprintf(stderr, "Usage: rio-clip get | rio-clip put [text]\n");
        return 2;
    }
    if (a == NULL) {
        perror("rio-clip: " CLIPBOARD_DEVICE);
        return 1;
    }
    if (put) {
        clipboard_put(a, text, what_to_put(argc, argv));
    } else {
        (void)!write(1, text, clipboard_take(a, text, sizeof text, NULL));
    }
    return 0;
}
