/* loopback: a large blocking write over 127.0.0.1 arrives whole.
 *
 * One thread accepts a connection and writes 600 KiB with one `write`; the
 * main thread connects, reads until the end and checks each byte. A reader
 * that gets nothing for five seconds says where the stream stopped. The
 * same again with a reader that takes 1 KiB at a time, slowly, so that the
 * writer meets a full window too. Exit 0 when both arrive whole. */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>

#define TOTAL (600u * 1024u)
#define PORT 8793

static unsigned char sent[TOTAL];

static unsigned char byte_at(uint32_t i) {
    return (unsigned char)(i * 31u + 7u);
}

static void *serve(void *arg) {
    int listener = *(int *)arg, c = accept(listener, NULL, NULL);
    ssize_t n = c >= 0 ? write(c, sent, TOTAL) : -1;
    if (n != (ssize_t)TOTAL) {
        printf("loopback: the writer wrote %zd of %u\n", n, TOTAL);
    }
    close(c);
    return NULL;
}

/* Reads to the end, `room` bytes at a time with `pause_us` between; the
 * count that arrived right, or -1 at a wrong byte. */
static long read_all(int s, size_t room, useconds_t pause_us) {
    static unsigned char got[65536];
    long total = 0;
    for (;;) {
        struct pollfd p = {.fd = s, .events = POLLIN};
        ssize_t n = poll(&p, 1, 5000) > 0 ? read(s, got, room) : -2;
        if (n == -2) {
            printf("loopback: nothing for five seconds after %ld bytes\n", total);
            return total;
        }
        if (n <= 0) {
            return total;
        }
        for (ssize_t i = 0; i < n; i++) {
            if (got[i] != byte_at((uint32_t)(total + i))) {
                return -1;
            }
        }
        total += n;
        usleep(pause_us);
    }
}

static int one_transfer(int listener, size_t room, useconds_t pause_us, const char *what) {
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(PORT), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    pthread_t server;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    long total;
    pthread_create(&server, NULL, serve, &listener);
    if (connect(s, (struct sockaddr *)&a, sizeof a) != 0) {
        perror("loopback: connect");
        return 1;
    }
    total = read_all(s, room, pause_us);
    close(s);
    pthread_join(server, NULL);
    printf("loopback: %s: %ld of %u bytes%s\n", what, total, TOTAL, total == (long)TOTAL ? "" : " WRONG");
    return total == (long)TOTAL ? 0 : 1;
}

int main(void) {
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(PORT), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    int listener = socket(AF_INET, SOCK_STREAM, 0), one = 1, bad;
    for (uint32_t i = 0; i < TOTAL; i++) {
        sent[i] = byte_at(i);
    }
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(listener, (struct sockaddr *)&a, sizeof a) != 0 || listen(listener, 4) != 0) {
        perror("loopback: listen");
        return 1;
    }
    bad = one_transfer(listener, 65536, 0, "a fast reader");
    bad += one_transfer(listener, 1024, 500, "a slow reader");
    printf("loopback: %s\n", bad == 0 ? "all ok" : "FAILED");
    return bad == 0 ? 0 : 1;
}
