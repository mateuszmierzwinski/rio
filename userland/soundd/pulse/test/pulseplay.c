/* pulseplay — a tone through libpulse-simple, written as a Linux program
 * would (plan E3.4): float32 stereo at 44.1 kHz, in writes of odd sizes that
 * end mid-frame, then drained.
 *
 *   pulseplay [seconds] */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include <pulse/error.h>
#include <pulse/simple.h>

int main(int argc, char **argv) {
    const pa_sample_spec ss = {PA_SAMPLE_FLOAT32LE, 44100, 2};
    double seconds = argc > 1 ? atof(argv[1]) : 5.0, phase = 0.0;
    static float buf[2 * 4410];
    int error = 0;
    pa_simple *s = pa_simple_new(NULL, "pulseplay", PA_STREAM_PLAYBACK, NULL, "tone", &ss, NULL, NULL, &error);
    if (s == NULL) {
        fprintf(stderr, "pulseplay: %s\n", pa_strerror(error));
        return 1;
    }
    for (long frames = 0; frames < (long)(seconds * 44100.0); frames += 4410) {
        for (int i = 0; i < 4410; i++, phase += 2.0 * M_PI * 392.0 / 44100.0) {
            buf[2 * i] = buf[2 * i + 1] = (float)(0.3 * sin(phase));
        }
        /* odd-sized writes: 1001 bytes ends a frame's middle every time */
        for (size_t at = 0; at < sizeof buf; at += 1001) {
            size_t n = sizeof buf - at < 1001 ? sizeof buf - at : 1001;
            if (pa_simple_write(s, (const char *)buf + at, n, &error) < 0) {
                fprintf(stderr, "pulseplay: %s\n", pa_strerror(error));
                return 1;
            }
        }
    }
    printf("pulseplay: latency %llu us before the drain\n", (unsigned long long)pa_simple_get_latency(s, &error));
    pa_simple_drain(s, &error);
    pa_simple_free(s);
    printf("pulseplay: %.1f s played through libpulse-simple\n", seconds);
    return 0;
}
