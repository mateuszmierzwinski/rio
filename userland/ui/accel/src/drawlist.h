/* drawlist — what the accelerant is asked to draw, as a list (plan E2.15).
 *
 * The desktop's 2D interface, the BeOS way: whoever draws says *what* (a
 * fill, a gradient, a rounded shape, a soft shadow, a picture, a glyph, a
 * clip), and the display server's one renderer puts it on the hardware.
 * Every item becomes one quad for one shader, so a whole frame is a few
 * draw calls. This half is pure: it builds the quads and the batches (runs
 * of quads that share a texture and a clip) and touches no GPU, so it is
 * tested on the host; `accel_vk.h` renders a list.
 *
 * Coordinates are pixels, the origin top left. Colours are 0xAARRGGBB, not
 * premultiplied, as the canvas's. */
#ifndef RIO_ACCEL_DRAWLIST_H
#define RIO_ACCEL_DRAWLIST_H

#include <stdbool.h>
#include <stdint.h>

#define ACCEL_NO_TEXTURE 0u /* texture 0 is the renderer's own white pixel */

/* How a quad's colour is made. */
enum accel_kind {
    ACCEL_SOLID = 0,   /* the colour, or a gradient between two, top to bottom */
    ACCEL_PICTURE = 1, /* the texture, times the colour */
    ACCEL_GLYPH = 2,   /* the colour, its alpha times the texture's red: text from an atlas */
    ACCEL_PICTURE_SOLID = 3, /* the texture as it is, known to have no see-through pixel: a solid quad */
    ACCEL_LAYER = 4,   /* the texture's pixels premultiplied by their alpha, as a compositor keeps its layers */
    ACCEL_GLASS = 5,   /* a small picture stretched over the shape, a veil over it, cut by a second picture's alpha */
    ACCEL_GLASS_SOLID = 6, /* the same where the second picture is known opaque and the first has no see-through pixel */
};

struct accel_rect {
    float x, y, w, h;
};

/* One quad as the shader takes it: 80 bytes, sixteen-byte rows. */
struct accel_quad {
    float rect[4];   /* x, y, w, h of the shape */
    float uv[4];     /* u0, v0, u1, v1 across the shape */
    float color[4];  /* r, g, b, a at the top */
    float color2[4]; /* and at the bottom */
    float shape[4];  /* corner radius; edge softness in pixels; kind; how far the quad reaches past the shape */
};

/* Which of the renderer's shaders paints a quad: runs of quads alike in it
 * are one draw. From ACCEL_PAINTS_SOLID on, the quad is solid. */
enum accel_paints {
    ACCEL_PAINTS_SHAPES,  /* fills with soft or round edges, pictures, glyphs: the long shader */
    ACCEL_PAINTS_LAYER,
    ACCEL_PAINTS_GLASS,
    ACCEL_PAINTS_SOLID,   /* a plain opaque fill or gradient */
    ACCEL_PAINTS_SOLID_PICTURE,
    ACCEL_PAINTS_SOLID_GLASS,
};

/* Quads drawn together: one texture (two for glass), one clip. */
struct accel_batch {
    uint32_t first, count;
    uint32_t texture;
    uint32_t mask; /* the second picture of glass quads; 0: none */
    int32_t clip_x, clip_y, clip_w, clip_h;
};

struct accel_list {
    struct accel_quad *quads;
    uint32_t n, room;
    struct accel_batch *batches;
    uint32_t nb, roomb;
    int32_t width, height;                 /* the target's */
    int32_t clip_x, clip_y, clip_w, clip_h; /* the clip new items get */
    uint32_t dropped;                      /* items that found no room */
};

/* Whether a quad hides everything under it and needs no blending: a plain
 * fill or gradient with square corners, hard edges and no see-through
 * colour. The renderer draws these first, nearest first, so that the
 * hardware sheds what they hide (README, "solid first"). So is a square
 * part of an opaque picture. */
bool accel_quad_solid(const struct accel_quad *q);

/* Which shader paints the quad. */
enum accel_paints accel_quad_paints(const struct accel_quad *q);

/* Where the run of the batch's quads that starts at `from` ends: the first
 * quad after it that another shader paints, or the batch's end. */
uint32_t accel_run_end(const struct accel_list *l, const struct accel_batch *b, uint32_t from);

/* An empty list over the caller's storage, for a target of that size. */
void accel_list_init(struct accel_list *l, struct accel_quad *quads, uint32_t room, struct accel_batch *batches,
                     uint32_t roomb, int32_t width, int32_t height);

/* Empties it; the clip is the whole target again. */
void accel_list_reset(struct accel_list *l);

/* What follows is drawn inside this rectangle only (cut to the target). */
void accel_clip(struct accel_list *l, int32_t x, int32_t y, int32_t w, int32_t h);
void accel_clip_none(struct accel_list *l);

void accel_fill(struct accel_list *l, struct accel_rect r, uint32_t color);
/* `top` at the top edge, `bottom` at the bottom. */
void accel_gradient(struct accel_list *l, struct accel_rect r, uint32_t top, uint32_t bottom);
/* A filled shape with round corners, its edge one pixel soft. */
void accel_round(struct accel_list *l, struct accel_rect r, float radius, uint32_t color);
/* The shadow of such a shape: the same outline, `blur` pixels soft, reaching `blur` past it. */
void accel_shadow(struct accel_list *l, struct accel_rect r, float radius, float blur, uint32_t color);
/* A texture's part (u, v from 0 to 1) into the rectangle, with round corners if asked, times `tint`. */
void accel_picture(struct accel_list *l, struct accel_rect r, uint32_t texture, struct accel_rect uv, float radius,
                   uint32_t tint);
/* The same for a texture the caller knows has no see-through pixel (a
 * window's contents): its square middle becomes solid quads, which the
 * renderer draws first and which hide what is under them for nothing; only
 * the round corners are left to blending. `radius` 0: one solid quad. */
void accel_picture_opaque(struct accel_list *l, struct accel_rect r, uint32_t texture, struct accel_rect uv, float radius);
/* A layer: a texture whose pixels are already multiplied by their alpha (a
 * window's shadow, its glass, what its program drew), laid over what is
 * there, all of it at `alpha` (255: as it is). */
void accel_layer(struct accel_list *l, struct accel_rect r, uint32_t texture, struct accel_rect uv, uint32_t alpha);
/* A layer with round corners: what a program drew, where its window is round. Cut to one corner
 * with the clip, it is that corner of the window's content. */
void accel_layer_round(struct accel_list *l, struct accel_rect r, uint32_t texture, struct accel_rect uv, float radius);
/* `part` of the picture that would fill `whole` with `uv`: its matching part
 * of the texture, as a solid quad when the texture is known to have no
 * see-through pixel there, as a layer (premultiplied) otherwise. What a
 * compositor draws of a window when only some of its rectangle is its own. */
void accel_part(struct accel_list *l, struct accel_rect whole, struct accel_rect uv, uint32_t texture,
                struct accel_rect part, bool solid);
/* Glass, the lens of a window: `patch`, a small picture of what lies under
 * the window, blurred (sampled smoothly: accel_texture_smooth), stretched
 * over `whole`; `veil` (0xAARRGGBB, premultiplied) laid over it; and the
 * result cut by the alpha of `mask`, a picture of the window's shape at the
 * window's size. Only `part` of the window is drawn. `solid`: the caller
 * knows that part opaque (the patch has no see-through pixel and the mask is
 * full there), so it hides what is under it and needs no mask. */
void accel_glass(struct accel_list *l, struct accel_rect whole, struct accel_rect part, uint32_t patch,
                 uint32_t mask, uint32_t veil, bool solid);
/* A glyph from an atlas (its coverage in the red channel), in `color`. */
void accel_glyph(struct accel_list *l, struct accel_rect r, uint32_t atlas, struct accel_rect uv, uint32_t color);

#endif
