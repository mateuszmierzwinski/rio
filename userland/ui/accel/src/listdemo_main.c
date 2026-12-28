/* listdemo — a program's list drawn by the GPU, judged against the software
 * picture of the same list (plan E2.17, its third step).
 *
 *   listdemo [-font file.ttf] [-ppm prefix]
 *
 * A window as a program of the desktop draws one (a ground, a bar, buttons,
 * words of several sizes) is said as a list (canvas/list.h). The canvas
 * replays it: the reference. The renderer draws it from quads and a glyph
 * atlas (fromlist.h), offscreen, and the picture is read back. Both are
 * compared a channel at a time. Exit 0 when the GPU's picture is the
 * software's within what quarter-pixel glyphs and one-pixel soft edges
 * differ by; with -ppm both pictures are written (prefix-gpu.ppm, -ref.ppm). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "accel_vk.h"
#include "drawlist.h"
#include "fromlist.h"

#define W 480
#define H 320
#define SIDE 512
#define GROUND 0xfff0f0f4u
#define FAR_LEVELS 24 /* a pixel this far off in a channel is counted */

static struct accel_quad quads[2048];
static struct accel_batch batches[64];
static struct canvas_item items[64];
static char pool[1024];
static uint8_t coverage[SIDE * SIDE], atlas_bgra[SIDE * SIDE * 4];
static uint32_t reference[W * H];
static uint8_t drawn[W * H * 4];

/* What a small window of the desktop holds. */
static void a_window(struct canvas_list *l) {
    static const char *const rows[] = {"Documents", "Pictures of the board", "minikern.bin", "Zażółć gęślą jaźń"};
    canvas_list_fill(l, (struct canvas_rect){0, 0, W, H}, GROUND);
    canvas_list_fill_over(l, (struct canvas_rect){0, 0, W, 34}, canvas_rgba(30, 70, 170, 200));
    canvas_list_text(l, 0, 14, 23, 17.0f, "Files — /home", canvas_rgba(255, 255, 255, 255));
    for (int32_t i = 0; i < 4; i++) {
        canvas_list_round_rect(l, (struct canvas_rect){12, 46 + i * 44, 300, 36}, 8,
                               i == 1 ? canvas_rgba(52, 120, 246, 255) : canvas_rgba(255, 255, 255, 255));
        canvas_list_text(l, 0, 26, 69 + i * 44, 15.0f, rows[i],
                         i == 1 ? canvas_rgba(255, 255, 255, 255) : canvas_rgba(20, 20, 30, 255));
    }
    canvas_list_round_rect(l, (struct canvas_rect){330, 46, 136, 124}, 16, canvas_rgba(0, 0, 0, 40));
    canvas_list_text(l, 0, 344, 100, 30.5f, "RIO", canvas_rgba(20, 20, 30, 230));
    canvas_list_text(l, 0, 344, 130, 11.0f, "4 items, 1 chosen", canvas_rgba(60, 60, 70, 255));
    canvas_list_round_rect(l, (struct canvas_rect){360, 270, 104, 34}, 17, canvas_rgba(52, 120, 246, 255));
    canvas_list_text(l, 0, 392, 292, 15.0f, "Open", canvas_rgba(255, 255, 255, 255));
}

static int load_font(const char *path, struct canvas_font *font) {
    static uint8_t ttf[4 << 20];
    FILE *f = fopen(path, "rb");
    size_t bytes = f != NULL ? fread(ttf, 1, sizeof ttf, f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    return bytes != 0 && canvas_font_load(font, ttf, bytes) == 0 ? 0 : -1;
}

/* The atlas's coverage as the picture the glyph shader samples: coverage in every colour channel. */
static void atlas_as_a_picture(void) {
    for (size_t i = 0; i < (size_t)SIDE * SIDE; i++) {
        atlas_bgra[i * 4] = atlas_bgra[i * 4 + 1] = atlas_bgra[i * 4 + 2] = coverage[i];
        atlas_bgra[i * 4 + 3] = 255;
    }
}

static void write_ppm(const char *prefix, const char *which, const uint8_t *bgra) {
    char path[256];
    FILE *f;
    snprintf(path, sizeof path, "%s-%s.ppm", prefix, which);
    f = fopen(path, "wb");
    if (f == NULL) {
        return;
    }
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (size_t i = 0; i < (size_t)W * H; i++) {
        const uint8_t rgb[3] = {bgra[i * 4 + 2], bgra[i * 4 + 1], bgra[i * 4]};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

/* How far the drawn picture is from the reference: 0 when near enough. */
static int judge(void) {
    const uint8_t *want = (const uint8_t *)reference;
    uint64_t sum = 0;
    uint32_t worst = 0, far = 0;
    for (size_t i = 0; i < (size_t)W * H; i++) {
        uint32_t most = 0;
        for (int ch = 0; ch < 3; ch++) {
            uint32_t d = (uint32_t)abs((int)drawn[i * 4 + ch] - (int)want[i * 4 + ch]);
            sum += d, most = d > most ? d : most;
        }
        worst = most > worst ? most : worst, far += most > FAR_LEVELS ? 1u : 0u;
    }
    printf("listdemo: against the software picture: %.3f levels a channel on average, %u at worst, %u of %d pixels more "
           "than %d off\n", (double)sum / (3.0 * W * H), worst, far, W * H, FAR_LEVELS);
    return (double)sum / (3.0 * W * H) < 1.0 && far < (uint32_t)(W * H / 100) ? 0 : 1;
}

/* The list on the GPU: its quads, the atlas as a picture, one frame, read back. */
static int draw(const struct canvas_list *in, const struct canvas_font *const *fonts) {
    struct accel *a = accel_open(true, W, H);
    struct canvas_atlas atlas;
    struct accel_list out;
    struct accel_from how = {.fonts = fonts, .font_count = 1, .atlas = &atlas};
    int rc = -1;
    if (a == NULL) {
        fprintf(stderr, "listdemo: no renderer\n");
        return -1;
    }
    canvas_atlas_init(&atlas, coverage, SIDE);
    atlas_as_a_picture();
    how.atlas_texture = accel_texture(a, SIDE, SIDE, atlas_bgra);
    accel_list_init(&out, quads, 2048, batches, 64, W, H);
    accel_from_list(&out, in, &how);
    atlas_as_a_picture();
    if (how.atlas_texture != 0 && accel_texture_update(a, how.atlas_texture, 0, 0, SIDE, SIDE, atlas_bgra, SIDE * 4) == 0 &&
        accel_frame(a, &out, GROUND, NULL) == 0) {
        rc = accel_read(a, drawn, W * 4);
    }
    printf("listdemo: %u items as %u quads in %u draws; %u glyphs kept in %d rows of the atlas; %u left out\n", in->count,
           out.n, out.nb, atlas.count, atlas.pen_y + atlas.row_h, how.left_out + out.dropped);
    accel_close(a);
    return rc;
}

int main(int argc, char **argv) {
    const char *font_path = "/usr/share/fonts/go/Go-Regular.ttf", *ppm = NULL;
    struct canvas ref = {reference, W, H, W};
    struct canvas_font font;
    const struct canvas_font *fonts[1] = {&font};
    struct canvas_list l;
    int rc;
    for (int i = 1; i + 1 < argc; i += 2) {
        if (strcmp(argv[i], "-font") == 0) {
            font_path = argv[i + 1];
        } else if (strcmp(argv[i], "-ppm") == 0) {
            ppm = argv[i + 1];
        }
    }
    if (load_font(font_path, &font) != 0) {
        fprintf(stderr, "listdemo: no font at %s\n", font_path);
        return 2;
    }
    canvas_list_init(&l, items, 64, pool, sizeof pool);
    a_window(&l);
    canvas_list_replay(&l, &ref, fonts, 1);
    rc = draw(&l, fonts);
    if (ppm != NULL) {
        write_ppm(ppm, "ref", (const uint8_t *)reference);
        write_ppm(ppm, "gpu", drawn);
    }
    return rc != 0 ? 1 : judge();
}
