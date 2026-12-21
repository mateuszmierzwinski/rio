/* bootlogo_pack — turns a picture of at most 256 colours into the C the boot
 * screen draws: a palette and runs of one colour, never across a line.
 *
 *   bootlogo_pack <name> <in.ppm>  > out.c
 *
 * The PPM is binary (P6, 8 bits); `kernel/scripts/make_bootlogo_art.sh` makes
 * it from the artwork with ImageMagick. A run is two bytes: its length (1 to
 * 255) and its colour's index. Host-only: nothing in the build runs it, and its
 * output is committed (as mocks are, Rule 17.2). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define MAX_COLOURS 256u

struct picture {
    unsigned width, height;
    uint32_t *pixels;
};

static int read_ppm(const char *path, struct picture *p) {
    FILE *in = fopen(path, "rb");
    unsigned max = 0;
    if (in == NULL || fscanf(in, "P6 %u %u %u", &p->width, &p->height, &max) != 3 || max != 255u ||
        fgetc(in) == EOF) {
        fprintf(stderr, "%s: not an 8-bit binary PPM\n", path);
        return 1;
    }
    p->pixels = malloc((size_t)p->width * p->height * sizeof *p->pixels);
    for (size_t i = 0; p->pixels != NULL && i < (size_t)p->width * p->height; i++) {
        int r = fgetc(in), g = fgetc(in), b = fgetc(in);
        if (b == EOF) {
            fprintf(stderr, "%s: short\n", path);
            return 1;
        }
        p->pixels[i] = (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
    }
    fclose(in);
    return p->pixels == NULL;
}

/* The colour's index in the palette, added when new; -1 past 256. */
static int index_of(uint32_t c, uint32_t *palette, unsigned *n) {
    for (unsigned i = 0; i < *n; i++) {
        if (palette[i] == c) {
            return (int)i;
        }
    }
    if (*n == MAX_COLOURS) {
        return -1;
    }
    palette[*n] = c;
    return (int)(*n)++;
}

static void print_palette(const char *name, const uint32_t *palette, unsigned n) {
    printf("static const uint32_t %s_palette[%u] = {", name, n);
    for (unsigned i = 0; i < n; i++) {
        printf("%s0x%06x,", i % 8u == 0u ? "\n    " : " ", palette[i]);
    }
    printf("\n};\n\n");
}

/* The runs of one line, appended to `out` at `*len`. */
static int pack_line(const struct picture *p, unsigned y, uint32_t *palette, unsigned *n,
                     uint8_t *out, size_t *len) {
    const uint32_t *row = p->pixels + (size_t)y * p->width;
    for (unsigned x = 0; x < p->width;) {
        unsigned run = 1;
        int idx = index_of(row[x], palette, n);
        if (idx < 0) {
            fprintf(stderr, "more than %u colours\n", MAX_COLOURS);
            return 1;
        }
        while (x + run < p->width && run < 255u && row[x + run] == row[x]) {
            run++;
        }
        out[(*len)++] = (uint8_t)run;
        out[(*len)++] = (uint8_t)idx;
        x += run;
    }
    return 0;
}

int main(int argc, char **argv) {
    struct picture p;
    uint32_t palette[MAX_COLOURS];
    unsigned n = 0;
    size_t len = 0;
    uint8_t *runs;
    if (argc != 3 || read_ppm(argv[2], &p) != 0) {
        fprintf(stderr, "usage: %s <name> <in.ppm> > out.c\n", argv[0]);
        return 2;
    }
    runs = malloc((size_t)p.width * p.height * 2u);
    for (unsigned y = 0; runs != NULL && y < p.height; y++) {
        if (pack_line(&p, y, palette, &n, runs, &len) != 0) {
            return 1;
        }
    }
    print_palette(argv[1], palette, n);
    printf("static const uint8_t %s_runs[%zu] = {", argv[1], len);
    for (size_t i = 0; i < len; i++) {
        printf("%s%u,", i % 16u == 0u ? "\n    " : " ", runs[i]);
    }
    printf("\n};\n\nconst struct bootlogo_art %s = {%u, %u, %s_palette, %u, %s_runs, %zu};\n", argv[1],
           p.width, p.height, argv[1], n, argv[1], len);
    return 0;
}
