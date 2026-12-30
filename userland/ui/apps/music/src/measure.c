#include "measure.h"

#include <pthread.h>
#include <stdio.h>

#include "media.h"

/* The one question and its answer, between the window's thread and the
 * measuring thread. */
static struct {
    pthread_t thread;
    bool started;
    pthread_mutex_t mu; /* protects everything below */
    pthread_cond_t asked_or_closing;
    char path[PLAYLIST_PATH];
    int64_t duration_ms;
    bool asked, answered, closing;
} m = {.mu = PTHREAD_MUTEX_INITIALIZER, .asked_or_closing = PTHREAD_COND_INITIALIZER};

/* How long the file plays; PLAYLIST_UNREADABLE when it is no music or does not say. */
static int64_t duration_of(const char *path) {
    AVFormatContext *file = media_open(path);
    int64_t ms = file != NULL && media_sound_stream(file) >= 0 ? media_duration_ms(file) : -1;
    if (file != NULL) {
        avformat_close_input(&file);
    }
    return ms >= 0 ? ms : PLAYLIST_UNREADABLE;
}

/* Waits for a question; false when the thread is to end instead. */
static bool wait_for_a_question(char path[PLAYLIST_PATH]) {
    bool asked;
    pthread_mutex_lock(&m.mu);
    while (!m.asked && !m.closing) {
        pthread_cond_wait(&m.asked_or_closing, &m.mu);
    }
    asked = m.asked && !m.closing;
    snprintf(path, PLAYLIST_PATH, "%s", m.path);
    pthread_mutex_unlock(&m.mu);
    return asked;
}

/* The measuring thread: a question, its answer, and again, until measure_close. */
static void *measure_files(void *unused) {
    char path[PLAYLIST_PATH];
    (void)unused;
    while (wait_for_a_question(path)) {
        int64_t ms = duration_of(path);
        pthread_mutex_lock(&m.mu);
        m.duration_ms = ms, m.asked = false, m.answered = true;
        pthread_mutex_unlock(&m.mu);
    }
    return NULL;
}

bool measure_start(void) {
    m.started = pthread_create(&m.thread, NULL, measure_files, NULL) == 0;
    return m.started;
}

bool measure_ask(const char *path) {
    bool free_to_ask;
    pthread_mutex_lock(&m.mu);
    free_to_ask = m.started && !m.asked && !m.answered;
    if (free_to_ask) {
        snprintf(m.path, sizeof m.path, "%s", path);
        m.asked = true;
        pthread_cond_signal(&m.asked_or_closing);
    }
    pthread_mutex_unlock(&m.mu);
    return free_to_ask;
}

bool measure_answer(char path[PLAYLIST_PATH], int64_t *duration_ms) {
    bool answered;
    pthread_mutex_lock(&m.mu);
    answered = m.answered;
    if (answered) {
        snprintf(path, PLAYLIST_PATH, "%s", m.path);
        *duration_ms = m.duration_ms;
        m.answered = false;
    }
    pthread_mutex_unlock(&m.mu);
    return answered;
}

void measure_close(void) {
    if (!m.started) {
        return;
    }
    pthread_mutex_lock(&m.mu);
    m.closing = true;
    pthread_cond_signal(&m.asked_or_closing);
    pthread_mutex_unlock(&m.mu);
    pthread_join(m.thread, NULL);
    m.started = false;
}
