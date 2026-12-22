/* porttest — message ports carrying handles on the board (plan X1.3,
 * docs/kernel/ports.md), from a program's side and an attacker's. One program,
 * copied to several paths so the policy can name them differently
 * (tests/ports/run_on_board.sh sets that up):
 *
 *   porttest private          private ports: messages, a memfd handed over and
 *                             mapped, a reply port, every limit and refusal
 *   porttest serve <name>     the owner: receive a client's reply port and
 *                             memfd, read the memfd, answer on the reply port
 *   porttest client <name>    a sender member: the other half of serve
 *   porttest deny <name>      not a member: refused both ways
 *   porttest notowner <name>  a sender member opening to receive: refused
 *   porttest dropped <name>   a name dropped from the policy: ENOENT both ways
 *
 * Each check prints "ok" or "FAIL" and the program exits non-zero on a FAIL. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

/* The kernel's numbers and shape (kernel/src/kernel/ports.h). */
#define PORT_SEND 0x4020b701u
#define PORT_RECEIVE 0xc020b702u
#define HANDLES_MAX 28
#define MESSAGE_MAX 65536u
#define MAGIC 0x504f5254u /* "PORT" */

struct port_message {
    uint32_t code;
    uint32_t bytes;
    uint64_t data;
    uint32_t handles;
    uint32_t flags;
    uint64_t handle;
};

static int failures;
static char buffer[MESSAGE_MAX + 1u];

static void say(int held, const char *what, long detail) {
    printf("%s  %s (%ld)\n", held ? "ok  " : "FAIL", what, detail);
    failures += held ? 0 : 1;
}

static long result(long rc) {
    return rc == -1 ? -errno : rc;
}

static long send_to(int fd, uint32_t code, const void *data, uint32_t bytes, const int *handles, uint32_t n) {
    struct port_message m = {.code = code, .bytes = bytes, .data = (uint64_t)(uintptr_t)data, .handles = n,
                             .handle = (uint64_t)(uintptr_t)handles};
    return result(ioctl(fd, PORT_SEND, &m));
}

/* RECEIVE into buffer and handles (room for n): 1, 0 at the end, or -errno;
 * *m says what came. */
static long receive_from(int fd, struct port_message *m, int *handles, uint32_t n) {
    memset(m, 0, sizeof *m);
    m->bytes = MESSAGE_MAX, m->data = (uint64_t)(uintptr_t)buffer;
    m->handles = n, m->handle = (uint64_t)(uintptr_t)handles;
    return result(ioctl(fd, PORT_RECEIVE, m));
}

static int new_port(void) {
    return open("/dev/port-new", O_RDWR);
}

static int memfd_with(uint32_t word) {
    int fd = memfd_create("porttest", MFD_CLOEXEC);
    if (fd >= 0 && (ftruncate(fd, 4096) != 0 || pwrite(fd, &word, sizeof word, 0) != (ssize_t)sizeof word)) {
        close(fd);
        return -1;
    }
    return fd;
}

/* The first word of what fd maps, or 0. */
static uint32_t mapped_word(int fd) {
    uint32_t *p = mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, 0);
    uint32_t word;
    if (p == MAP_FAILED) {
        return 0;
    }
    word = *p;
    munmap(p, 4096);
    return word;
}

static int open_descriptors(void) {
    int n = 0;
    for (int fd = 0; fd < 256; fd++) {
        n += fcntl(fd, F_GETFD) >= 0 ? 1 : 0;
    }
    return n;
}

/* ── private ports ───────────────────────────────────────────────────────── */

static void bytes_come_back(int r) {
    struct port_message m;
    struct pollfd pfd = {.fd = r, .events = POLLIN | POLLOUT};
    say(send_to(r, 7, "hello", 5, NULL, 0) == 0, "a port sends to itself", 0);
    say(poll(&pfd, 1, 0) == 1 && (pfd.revents & (POLLIN | POLLOUT)) == (POLLIN | POLLOUT), "poll: a message waits, room",
        pfd.revents);
    say(receive_from(r, &m, NULL, 0) == 1 && m.code == 7 && m.bytes == 5 && memcmp(buffer, "hello", 5) == 0,
        "the message comes back whole", m.bytes);
    pfd.revents = 0;
    say(poll(&pfd, 1, 0) == 1 && (pfd.revents & POLLIN) == 0, "poll: nothing waits now", pfd.revents);
}

static void a_memfd_is_handed_over(int r) {
    struct port_message m;
    int fd = memfd_with(MAGIC), got = -1;
    say(send_to(r, 1, NULL, 0, &fd, 1) == 0, "a memfd sent as a handle", fd);
    close(fd); /* the kernel holds it now */
    say(receive_from(r, &m, &got, 1) == 1 && m.handles == 1 && got >= 0, "it arrives as a descriptor", got);
    say(mapped_word(got) == MAGIC, "the receiver maps it and reads what the sender wrote", (long)mapped_word(got));
    say((fcntl(got, F_GETFD) & FD_CLOEXEC) != 0, "a received descriptor is close-on-exec", fcntl(got, F_GETFD));
    close(got);
}

static void a_reply_port_becomes_a_send_end(int r) {
    struct port_message m;
    int q = new_port(), s = -1, nothing[1];
    say(send_to(r, 2, NULL, 0, &q, 1) == 0, "a port's receiving descriptor sent as a handle", q);
    say(receive_from(r, &m, &s, 1) == 1 && s >= 0, "arrives", s);
    say(send_to(s, 3, "pong", 4, NULL, 0) == 0, "and sends to that port", 0);
    say(receive_from(q, &m, NULL, 0) == 1 && m.code == 3 && memcmp(buffer, "pong", 4) == 0, "where it arrives", m.code);
    say(receive_from(s, &m, nothing, 1) == -EBADF, "but it cannot receive: receive rights never travel", 0);
    close(s);
    close(q);
}

static void too_little_room_keeps_the_message(int r) {
    struct port_message m = {.bytes = 10, .data = (uint64_t)(uintptr_t)buffer};
    int fd = memfd_with(1), got = -1;
    send_to(r, 4, buffer, 100, &fd, 1);
    close(fd);
    say(result(ioctl(r, PORT_RECEIVE, &m)) == -EMSGSIZE && m.bytes == 100 && m.handles == 1,
        "too little room: EMSGSIZE and the sizes needed", m.bytes);
    say(receive_from(r, &m, NULL, 0) == -EMSGSIZE && m.handles == 1, "no room for its handle: the same", m.handles);
    say(receive_from(r, &m, &got, 1) == 1 && m.bytes == 100 && got >= 0, "the message stayed, handle and all", got);
    close(got);
}

/* Every refused SEND leaves nothing queued and no reference behind. */
static void hostile_sends_are_refused(int r) {
    int fds[HANDLES_MAX + 1], fd = memfd_with(1), before = open_descriptors();
    struct port_message m = {.flags = 1};
    for (int i = 0; i <= HANDLES_MAX; i++) {
        fds[i] = fd;
    }
    say(send_to(r, 0, buffer, MESSAGE_MAX + 1u, NULL, 0) == -EMSGSIZE, "a message past 64 KiB", 0);
    say(send_to(r, 0, NULL, 0, fds, HANDLES_MAX + 1) == -EMSGSIZE, "29 handles", 0);
    say(send_to(r, 0, NULL, 0, NULL, 0xffffffffu) == -EMSGSIZE, "a handle count that wraps", 0);
    say(result(ioctl(r, PORT_SEND, &m)) == -EINVAL, "flags the kernel does not know", 0);
    fds[3] = 999;
    say(send_to(r, 0, NULL, 0, fds, 5) == -EBADF, "a handle that is not the sender's descriptor", 0);
    say(send_to(r, 0, (void *)16, 8, NULL, 0) == -EFAULT, "bytes from an address nobody mapped", 0);
    say(send_to(r, 0, NULL, 0, (int *)16, 1) == -EFAULT, "handles from an address nobody mapped", 0);
    say(result(ioctl(r, PORT_SEND, (void *)16)) == -EFAULT, "a request nobody mapped", 0);
    say(result(ioctl(r, 0x4020b7ffu, &m)) == -ENOTTY, "a request a port does not know", 0);
    say(receive_from(r, &m, fds, 0) == -EAGAIN, "nothing of them was queued", 0);
    close(fd);
    say(open_descriptors() == before - 1, "and no descriptor was left behind", open_descriptors());
}

/* A receive that faults on its own buffers loses nothing and installs
 * nothing. */
static void a_faulting_receive_keeps_the_message(int r) {
    struct port_message m = {.bytes = 8, .data = (uint64_t)(uintptr_t)buffer, .handles = 1, .handle = 16};
    int fd = memfd_with(5), got = -1, before;
    send_to(r, 9, "x", 1, &fd, 1);
    close(fd);
    before = open_descriptors();
    say(result(ioctl(r, PORT_RECEIVE, &m)) == -EFAULT, "handles to an address nobody mapped: EFAULT", 0);
    say(open_descriptors() == before, "and no descriptor stays installed", open_descriptors() - before);
    say(receive_from(r, &m, &got, 1) == 1 && m.code == 9 && mapped_word(got) == 5, "the message is still there", got);
    close(got);
}

static void floods_are_bounded(int r) {
    struct port_message m;
    int sent = 0, taken = 0;
    while (send_to(r, 0, NULL, 0, NULL, 0) == 0 && sent < 1000) {
        sent++;
    }
    say(sent == 128, "a queue takes 128 messages, then EAGAIN", sent);
    while (receive_from(r, &m, NULL, 0) == 1) {
        taken++;
    }
    say(taken == 128, "and gives back all 128", taken);
    for (sent = 0; send_to(r, 0, buffer, MESSAGE_MAX, NULL, 0) == 0 && sent < 1000;) {
        sent++;
    }
    say(sent == 31, "2 MiB: 31 messages of 64 KiB", sent);
    while (receive_from(r, &m, NULL, 0) == 1) {
    }
}

/* ── the ends of a conversation ──────────────────────────────────────────── */

/* A send end of a new port, which *rx receives. */
static int send_end_of_new_port(int r, int *rx) {
    struct port_message m;
    int s = -1;
    *rx = new_port();
    send_to(r, 0, NULL, 0, rx, 1);
    receive_from(r, &m, &s, 1);
    return s;
}

static void the_last_sender_ends_the_stream(int r) {
    struct port_message m;
    struct pollfd pfd;
    int p, s = send_end_of_new_port(r, &p);
    pid_t child = fork();
    if (child == 0) {
        _exit(send_to(s, 11, "bye", 3, NULL, 0) == 0 ? 0 : 1);
    }
    close(s);
    waitpid(child, NULL, 0);
    fcntl(p, F_SETFL, 0); /* blocking: the end must not wait */
    say(receive_from(p, &m, NULL, 0) == 1 && m.code == 11, "a child's message arrives", m.code);
    pfd = (struct pollfd){.fd = p, .events = POLLIN};
    say(poll(&pfd, 1, 0) == 1 && (pfd.revents & POLLHUP) != 0, "poll: hung up once every sender is gone", pfd.revents);
    say(receive_from(p, &m, NULL, 0) == 0, "and RECEIVE says the end (0)", 0);
    close(p);
}

static void a_gone_receiver_is_epipe(int r) {
    int p, s = send_end_of_new_port(r, &p), fd = memfd_with(1);
    struct pollfd pfd = {.fd = s, .events = POLLOUT};
    send_to(s, 0, NULL, 0, &fd, 1); /* queued, then thrown away with its handle */
    close(fd);
    close(p);
    say(send_to(s, 0, NULL, 0, NULL, 0) == -EPIPE, "a port nobody receives from: EPIPE", 0);
    say(poll(&pfd, 1, 0) == 1 && (pfd.revents & POLLERR) != 0, "poll says so", pfd.revents);
    close(s);
}

/* A port's own receiving end sent into its own queue travels as a send end:
 * the queue never holds its own receiver, so it can always be freed. */
static void a_port_sent_to_itself_is_no_cycle(int r) {
    struct port_message m;
    int p = new_port(), s = -1, nothing[1];
    say(send_to(p, 0, NULL, 0, &p, 1) == 0, "a port sent into its own queue", 0);
    close(p); /* freed with what it holds */
    p = new_port();
    send_to(p, 0, NULL, 0, &p, 1);
    say(receive_from(p, &m, &s, 1) == 1 && receive_from(s, &m, nothing, 1) == -EBADF,
        "comes out as a send end, never a receiver", s);
    close(s);
    close(p);
    (void)r;
}

static long proc_ports_number(const char *after) {
    char text[4096];
    int fd = open("/proc/ports", O_RDONLY);
    ssize_t n = fd >= 0 ? read(fd, text, sizeof text - 1) : -1;
    const char *at;
    if (fd >= 0) {
        close(fd);
    }
    text[n > 0 ? n : 0] = '\0';
    at = strstr(text, after);
    return at != NULL ? strtol(at + strlen(after), NULL, 10) : -1;
}

static void as_private(void) {
    long ports_before = proc_ports_number("private: "), descriptors = open_descriptors();
    int r = new_port();
    say(r >= 0, "/dev/port-new gives a port", r);
    fcntl(r, F_SETFL, O_NONBLOCK);
    bytes_come_back(r);
    a_memfd_is_handed_over(r);
    a_reply_port_becomes_a_send_end(r);
    too_little_room_keeps_the_message(r);
    hostile_sends_are_refused(r);
    a_faulting_receive_keeps_the_message(r);
    floods_are_bounded(r);
    the_last_sender_ends_the_stream(r);
    a_gone_receiver_is_epipe(r);
    a_port_sent_to_itself_is_no_cycle(r);
    say(open("/dev/port-new", O_WRONLY) < 0 && errno == EINVAL, "a port opened only to send has no receiver: EINVAL", 0);
    close(r);
    say(proc_ports_number("private: ") == ports_before, "every private port freed", proc_ports_number("private: "));
    say(proc_ports_number("all queues: ") == 0, "and nothing left queued anywhere", proc_ports_number("all queues: "));
    say(open_descriptors() == descriptors, "no descriptor left open", open_descriptors());
}

/* ── named ports ─────────────────────────────────────────────────────────── */

static void device_of(const char *name, char *out, size_t room) {
    snprintf(out, room, "/dev/port/%s", name);
}

/* The owner: one client's message (a reply port and a memfd), answered. */
static void serve(const char *name) {
    char path[128];
    struct port_message m;
    int rx, handles[2] = {-1, -1};
    device_of(name, path, sizeof path);
    rx = open(path, O_RDONLY);
    say(rx >= 0, "the owner opens the named port to receive", rx);
    say(open(path, O_RDONLY) < 0 && errno == EBUSY, "a second receiver: EBUSY", 0);
    say(send_to(rx, 0, NULL, 0, &rx, 1) == -EBADF, "the receiving end cannot send", 0);
    say(receive_from(rx, &m, handles, 2) == 1 && m.handles == 2, "a client's message arrives", m.handles);
    say(mapped_word(handles[1]) == MAGIC, "with the client's memfd, mapped here", (long)mapped_word(handles[1]));
    say(send_to(handles[0], 1, "pong", 4, &rx, 1) == -EINVAL, "a named port's receiving end cannot be sent", 0);
    say(send_to(handles[0], 1, "pong", 4, NULL, 0) == 0, "the answer goes on the client's reply port", 0);
}

static void client(const char *name) {
    char path[128];
    struct port_message m;
    int tx, handles[2] = {new_port(), memfd_with(MAGIC)};
    device_of(name, path, sizeof path);
    tx = open(path, O_WRONLY);
    say(tx >= 0, "a sender member opens the named port", tx);
    say(send_to(tx, 1, "ping", 4, handles, 2) == 0, "and sends its reply port and a memfd", 0);
    say(receive_from(handles[0], &m, NULL, 0) == 1 && memcmp(buffer, "pong", 4) == 0, "the server's answer comes", m.code);
}

static void as_stranger(const char *name) {
    char path[128];
    device_of(name, path, sizeof path);
    say(open(path, O_WRONLY) < 0 && errno == EACCES, "a stranger cannot send", errno);
    say(open(path, O_RDONLY) < 0 && errno == EACCES, "nor receive", errno);
}

static void after_the_drop(const char *name) {
    char path[128];
    device_of(name, path, sizeof path);
    say(open(path, O_WRONLY) < 0 && errno == ENOENT, "a dropped name cannot be sent to", errno);
    say(open(path, O_RDONLY) < 0 && errno == ENOENT, "nor received from", errno);
}

static void as_sender_not_owner(const char *name) {
    char path[128];
    device_of(name, path, sizeof path);
    say(open(path, O_RDONLY) < 0 && errno == EACCES, "a sender member cannot receive", errno);
    say(open(path, O_RDWR) < 0 && errno == EINVAL, "nor open both ways", errno);
}

int main(int argc, char **argv) {
    const char *what = argc > 1 ? argv[1] : "", *name = argc > 2 ? argv[2] : "test.port";
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (strcmp(what, "private") == 0) as_private();
    else if (strcmp(what, "serve") == 0) serve(name);
    else if (strcmp(what, "client") == 0) client(name);
    else if (strcmp(what, "deny") == 0) as_stranger(name);
    else if (strcmp(what, "notowner") == 0) as_sender_not_owner(name);
    else if (strcmp(what, "dropped") == 0) after_the_drop(name);
    else {
        fprintf(stderr, "usage: porttest private|serve|client|deny|notowner|dropped [name]\n");
        return 2;
    }
    return failures != 0;
}
