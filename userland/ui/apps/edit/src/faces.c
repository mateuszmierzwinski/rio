#include "faces.h"

#include <stdio.h>
#include <stdlib.h>

#define FONT_BYTES_MAX (4L << 20)
#define FIRST ' '       /* the first character the tables hold */
#define KEPT 95u        /* ' ' up to '~' */
#define COLUMNS (KEPT + 1u) /* a character's row: nothing after it, then each character after it */
#define UNKNOWN (-1.0f)

static const char *const face_path[FACES] = {
    [FACE_REGULAR] = "/usr/share/fonts/go/Go-Regular.ttf",
    [FACE_BOLD] = "/usr/share/fonts/go/Go-Bold.ttf",
    [FACE_MONO] = "/usr/share/fonts/go/Go-Mono.ttf",
};
static const char ui_path[] = "/usr/share/fonts/inter/Inter-Medium.ttf";

/* A system font read and loaded, and told which of the system's it is; its bytes in `*bytes`, the caller's to free. */
static bool load_font(struct canvas_font *font, uint8_t **bytes, const char *path) {
    FILE *file = fopen(path, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    bool read = n > 0 && n < FONT_BYTES_MAX && fseek(file, 0, SEEK_SET) == 0 && (*bytes = malloc((size_t)n)) != NULL &&
                fread(*bytes, 1, (size_t)n, file) == (size_t)n;
    if (file != NULL) {
        fclose(file);
    }
    return read && canvas_font_load(font, *bytes, (size_t)n) == 0 && canvas_font_is(font, path);
}

bool faces_load(struct faces *f, const char **missing) {
    *f = (struct faces){0};
    for (int face = 0; face < FACES; face++) {
        if (!load_font(&f->font[face], &f->bytes[face], face_path[face])) {
            *missing = face_path[face];
            return false;
        }
    }
    *missing = ui_path;
    return load_font(&f->ui, &f->ui_bytes, ui_path);
}

void faces_free(struct faces *f) {
    for (int face = 0; face < FACES; face++) {
        canvas_font_free(&f->font[face]);
        free(f->bytes[face]);
        for (uint32_t size = 0; size < STYLE_SIZES; size++) {
            free(f->advance[face][size]);
        }
    }
    canvas_font_free(&f->ui);
    free(f->ui_bytes);
    *f = (struct faces){0};
}

const struct canvas_font *faces_font(const struct faces *f, struct style style) {
    return &f->font[style.face < FACES ? style.face : FACE_REGULAR];
}

/* The table for a style's face and size, made empty when it is first asked for; NULL with no memory. */
static float *table_for(struct faces *f, struct style style) {
    float **table = &f->advance[style.face][style.size];
    if (*table == NULL && (*table = malloc(KEPT * COLUMNS * sizeof **table)) != NULL) {
        for (uint32_t i = 0; i < KEPT * COLUMNS; i++) {
            (*table)[i] = UNKNOWN;
        }
    }
    return *table;
}

static bool is_kept(uint32_t cp) {
    return cp >= FIRST && cp < FIRST + KEPT;
}

float faces_measure(void *ctx, struct style style, uint32_t cp, uint32_t next) {
    struct faces *f = ctx;
    const struct canvas_font *font = faces_font(f, style);
    float px = style_px(style);
    float *table, *kept;
    if (style.face >= FACES || style.size >= STYLE_SIZES || !is_kept(cp) || (next != 0 && !is_kept(next))) {
        return canvas_glyph_advance(font, px, cp, next);
    }
    table = table_for(f, style);
    if (table == NULL) {
        return canvas_glyph_advance(font, px, cp, next);
    }
    kept = &table[(cp - FIRST) * COLUMNS + (next != 0 ? next - FIRST + 1u : 0u)];
    if (*kept < 0.0f) {
        *kept = canvas_glyph_advance(font, px, cp, next);
    }
    return *kept;
}
