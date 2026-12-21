/* bootlogo_render — the boot screen as a host draws it, so it can be seen
 * without the board: `bootlogo_render <width> <height> <frame> <out.ppm>`
 * writes one frame as a binary PPM. Frames 0 to 47 are one back-and-forth. */
#include <stdio.h>
#include <stdlib.h>

#include "core/bootlogo.h"

static int write_ppm(const struct bootlogo_frame *f, const char *path) {
    FILE *out = fopen(path, "wb");
    if (out == NULL) {
        perror(path);
        return 1;
    }
    fprintf(out, "P6\n%u %u\n255\n", f->width, f->height);
    for (size_t i = 0; i < (size_t)f->width * f->height; i++) {
        unsigned char rgb[3] = {(unsigned char)(f->pixels[i] >> 16), (unsigned char)(f->pixels[i] >> 8),
                                (unsigned char)f->pixels[i]};
        fwrite(rgb, 1, 3, out);
    }
    return fclose(out) == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
    struct bootlogo_frame f;
    int rc;
    if (argc != 5) {
        fprintf(stderr, "usage: %s <width> <height> <frame> <out.ppm>\n", argv[0]);
        return 2;
    }
    f.width = (uint32_t)strtoul(argv[1], NULL, 10);
    f.height = (uint32_t)strtoul(argv[2], NULL, 10);
    f.stride = f.width;
    f.pixels = calloc((size_t)f.width * f.height, sizeof *f.pixels);
    if (f.pixels == NULL || !bootlogo_draw(&f, (uint32_t)strtoul(argv[3], NULL, 10))) {
        fprintf(stderr, "%s: cannot draw a %ux%u frame\n", argv[0], f.width, f.height);
        return 1;
    }
    rc = write_ppm(&f, argv[4]);
    free(f.pixels);
    return rc;
}
