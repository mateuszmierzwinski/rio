/* soundapply — see soundapply.h. */
#include "soundapply.h"

#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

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

uint32_t soundapply_list(struct soundout *out, uint32_t max, uint32_t *chosen) {
    char kernel[2048], conf[512];
    uint32_t n = soundout_list(read_small_file(SOUNDOUT_KERNEL, kernel, sizeof kernel) ? kernel : NULL, out, max);
    *chosen = soundout_chosen(read_small_file(SOUNDOUT_CONF, conf, sizeof conf) ? conf : NULL, out, n);
    return n;
}

/* The sound server started again with its new options. */
static void restart_the_sound_server(void) {
    pid_t child = fork();
    if (child == 0) {
        execl("/sbin/rc-service", "rc-service", "soundd", "restart", (char *)NULL);
        _exit(127);
    }
    if (child > 0) {
        (void)waitpid(child, NULL, 0);
    }
}

bool soundapply_choose(const struct soundout *o) {
    char conf[512];
    FILE *f = soundout_conf(o, conf, sizeof conf) ? fopen(SOUNDOUT_CONF, "w") : NULL;
    if (f == NULL) {
        return false;
    }
    fputs(conf, f);
    fclose(f);
    restart_the_sound_server();
    return true;
}
