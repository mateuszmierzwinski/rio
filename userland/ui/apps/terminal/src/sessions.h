/* sessions — the Terminal's tabs (plan E4.11): each a pty with a program on
 * it and the screen (vt.h) that program draws on. All of them are fed
 * whether or not they show, so a tab in the background keeps up. */
#ifndef RIO_TERMINAL_SESSIONS_H
#define RIO_TERMINAL_SESSIONS_H

#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

#include "vt.h"

#define SESSIONS 8u /* as many as a window shows small tabs (WINDOW_TABS) */
#define SESSION_NAME 24u
#define SESSION_NONE (-1)

struct session {
    bool used;
    int master;
    pid_t child;
    char name[SESSION_NAME];
    uint32_t colour; /* its tab's: 0x00RRGGBB, 0 none */
    struct vt vt;
};

/* Session i, or NULL past the last. */
struct session *session_at(uint32_t i);

/* A new session running `command` on a screen of cols x rows: its index, or
 * SESSION_NONE when all are taken or the pty or the program could not be had. */
int32_t session_open(char *const *command, int32_t cols, int32_t rows);

/* The session ended: its program told to hang up, its pty closed. */
void session_close(uint32_t i);

/* The programs of closed sessions that have ended since are taken off the
 * process table (a closed session's program ends in its own time). */
void sessions_reap(void);

/* What session i's program wrote since the last look, onto its screen, the
 * screen's answers sent back: how many bytes came, or -1 when the program
 * is gone. */
int session_pump(uint32_t i);

/* Bytes down session i's pty (keys). */
void session_write(uint32_t i, const char *bytes, uint32_t n);

/* Every session's screen made cols x rows and its program told. */
void sessions_resize(int32_t cols, int32_t rows);

uint32_t sessions_count(void);

/* A used session other than `from`, looking onwards (`step` 1) or back
 * (-1) and round; SESSION_NONE when there is no other. */
int32_t session_beside(uint32_t from, int32_t step);

#endif
