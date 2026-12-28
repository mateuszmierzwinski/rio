/* scene — displayd's core (plan E4.3): the desktop's picture, its windows in
 * z-order, what changed, and the composition of what changed.
 *
 * The picture is built bottom up into a back buffer, only where damaged: the
 * wallpaper, each window's shadow, its glass, its surface, then the panel. A
 * window's glass is Matt's lens (canvas_glass_patch): a patch cut from what is
 * composed *below* that window, at patch size only, then scaled to the window
 * and kept until what is below it changes. The scene knows nothing of
 * /dev/fb0: it is handed a back buffer, and says which rectangles to show. */
#ifndef DISPLAYD_SCENE_H
#define DISPLAYD_SCENE_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "list.h"
#include "text.h"
#include "effects.h"

#define SCENE_WINDOWS_MAX 32u
#define SCENE_DAMAGE_MAX 16u
#define SCENE_CHANGED_MAX 4u

struct window {
    uint32_t id;           /* 0: the slot is free */
    struct canvas_rect at; /* on the screen */
    struct canvas surface; /* its pixels, premultiplied, drawn over its glass */
    struct canvas glass;   /* the lens, at the window's size; kept until stale */
    bool glass_stale;
    bool glass_opaque;     /* cut wholly from the screen: opaque between its corner rows */
    struct canvas shadow;  /* made once per size */
    int32_t shadow_pad;
    bool external;         /* the surface is a program's memory: never freed here */
    bool opaque;           /* the surface's fourth byte is not an alpha (the GPU's XRGB): copied, never blended */
    bool hidden;           /* on a plane of its own while dragged (E4.7): not composed */
    struct canvas frame;   /* the server's decorations over the surface; px NULL: none */
    /* Its BeOS tab (height 0: a plain rounded rectangle): the glass is cut to
     * the tab and the body, a program's pixels show in the body only, and
     * clicks right of the tab fall through to what is below. */
    struct canvas_tab tab;
    /* The program draws its own title bar and shadow (a GTK window with its
     * header bar): no glass, no shadow, no tab, its pixels as they are. */
    bool bare;
    /* A bare window's own part (its program's window geometry, inside its
     * transparent shadow margin): only there does it take the pointer, so a
     * click on the margin reaches what is below. Empty: all of it. */
    struct canvas_rect inner;
    /* For a composer that keeps copies of the layers (gpu.h): the stamps go
     * up each time the shadow or the glass is drawn anew, and `changed` are
     * the parts of the surface and the frame (in the window) drawn since
     * scene_taken. scene_compose reads none of them. */
    uint32_t shadow_stamp, glass_stamp;
    uint32_t frame_stamp; /* up each time the frame is handed out to be drawn into (scene_frame) */
    struct canvas_rect changed[SCENE_CHANGED_MAX]; /* apart: two small parts far from each other are not one large one */
    uint32_t nchanged;
    /* With scene_patches_only: the lens before it is scaled to the window (the
     * patch cut from below, blurred and frosted, 64 pixels on its long side),
     * which that composer scales, veils and shapes itself; `glass` is then
     * not made. px NULL until the first. */
    struct canvas patch;
    /* What its program said it draws (REQ_SAY; whoever took the request owns
     * it): a composer that draws lists draws the body from this and does
     * not read `surface`. NULL: none. scene_compose reads the pixels. */
    const struct canvas_list *said;
    /* The program did not draw what it said: `surface` holds something older
     * until scene_paint_said draws the list into it. A composer that reads
     * pixels asks for that first. */
    bool unpainted;
    /* What was said names the window's own pixels somewhere (a picture): a
     * composer that draws the list needs the window's picture too. */
    bool said_pixels;
};

struct scene {
    const struct canvas_font *const *fonts; /* the system's, for scene_paint_said; NULL: none */
    uint32_t font_count;
    struct canvas back;          /* the composed picture */
    const struct canvas *wallpaper;
    const struct canvas *panel;  /* drawn on top, at panel_at; NULL: none */
    struct canvas_rect panel_at;
    bool panel_under;            /* the panel lies on the wallpaper, under every window (scene_set_panel_under) */
    /* The panel said (scene_say_panel): its glass a picture of its own, its
     * content a list in the panel's coordinates. `panel` then holds older
     * pixels (`panel_unpainted`) until scene_paint_said makes them. */
    const struct canvas *panel_glass;
    const struct canvas_list *panel_said;
    uint32_t panel_glass_stamp; /* moves when the glass was drawn again */
    bool panel_unpainted;
    struct canvas_glass glass;
    bool patches_only;           /* scene_patches_only */
    int32_t radius;              /* windows' corners */
    /* Laid over the glass of every tabbed window, so a light window is light
     * wherever its program's pixels are clear (0: none). Premultiplied. */
    canvas_color veil;
    struct window window[SCENE_WINDOWS_MAX];
    uint32_t order[SCENE_WINDOWS_MAX]; /* slots, bottom first */
    uint32_t windows, next_id;
    struct canvas_rect damage[SCENE_DAMAGE_MAX];
    /* The lowest layer each damage came from: the order index of the window
     * that changed, or -1 (the wallpaper, or not known). A window's glass is
     * what is below it, so only damage from below makes it stale. */
    int32_t origin[SCENE_DAMAGE_MAX];
    uint32_t damaged;
    /* Where the time goes, when a clock is given (seconds, summed): making glass
     * again, composing, and showing. NULL: not measured. */
    double (*clock)(void);
    double spent_glass, spent_compose, spent_show;
    uint64_t pixels; /* composed, summed */
};

/* An empty scene over `wallpaper` (as big as `back`), all of it damaged. */
void scene_init(struct scene *s, struct canvas back, const struct canvas *wallpaper);

/* A window on top, its surface `w` x `h` (zeroed: clear until drawn); its id,
 * or 0 when the scene is full or memory ran out. */
uint32_t scene_open(struct scene *s, struct canvas_rect at);

/* A window on top whose pixels are a program's (plan E4.6): `surface` is used
 * where it is and never freed by the scene; with `framed`, a frame layer the
 * server draws its decorations into (scene_frame) is put over it. Its id, or
 * 0 as scene_open. */
uint32_t scene_open_on(struct scene *s, struct canvas_rect at, struct canvas surface, bool framed);

/* A program's window showing other pixels of the size it has (a program that
 * keeps two pictures and shows the finished one): `changed`, the part of it
 * that differs from what was shown, is composed again. `opaque` says its fourth byte is no alpha (what the GPU
 * draws for a window is XRGB): it is then copied, where blending 900,000
 * pixels by a byte that means nothing took 100 ms a frame. 0, or -1 for an
 * id that is not open, not a program's, or a surface of another size. */
int scene_show(struct scene *s, uint32_t id, struct canvas surface, bool opaque, struct canvas_rect changed);

/* A program's window given a new size and its pixels at `surface` (that size):
 * its glass, shadow and frame made again. 0, or -1 for an id that is not
 * open, not a program's, or no memory (the window is then as it was). */
int scene_resize(struct scene *s, uint32_t id, struct canvas surface);

/* A window taken out of the composition (shown on a plane of its own
 * meanwhile) or put back: what it covered is damaged either way. Moving a
 * hidden window damages nothing. */
void scene_hide(struct scene *s, uint32_t id, bool hidden);

/* Where window `id` is on the screen: 0 and *at, or -1 for one not open. */
int scene_place(const struct scene *s, uint32_t id, struct canvas_rect *at);

/* Window `id` given a tab (height 0: none): its glass and shadow made again
 * to that shape. Nothing for an id that is not open. */
void scene_set_tab(struct scene *s, uint32_t id, struct canvas_tab tab);

/* The window becomes bare (see struct window): its glass and shadow let go,
 * its tab gone; it stays so through resizes. */
void scene_set_bare(struct scene *s, uint32_t id);

/* How frosted tabbed windows are (the veil over their glass) changed: every
 * window's glass is made again. Nothing when it is the veil already. */
void scene_set_veil(struct scene *s, canvas_color veil);

/* A bare window's own part, in its own coordinates (see struct window);
 * clipped to the window. Ignored for a window that is not bare. */
void scene_set_inner(struct scene *s, uint32_t id, struct canvas_rect inner);

/* Whether screen (x, y) is window w's: inside its rectangle and its shape. */
bool scene_window_contains(const struct window *w, int32_t x, int32_t y);

/* A window's frame layer, or NULL when it has none. */
struct canvas *scene_frame(struct scene *s, uint32_t id);

/* The window's surface to draw into, or NULL for an id that is not open. Say
 * what was drawn with scene_window_changed. */
struct canvas *scene_surface(struct scene *s, uint32_t id);
void scene_window_changed(struct scene *s, uint32_t id, struct canvas_rect inside);

/* The window's content is this list from now on (NULL: its pixels again);
 * all of it counts as changed. The list stays the caller's. `unpainted`: its
 * program drew no pixels for it. */
void scene_say(struct scene *s, uint32_t id, const struct canvas_list *said, bool unpainted);

/* The panel's content is this list over this glass from now on (both NULL:
 * its pixels again). `glass_changed`: the glass was drawn again. Both stay
 * the caller's. The caller damages what changed, as it does for pixels. */
void scene_say_panel(struct scene *s, const struct canvas *glass, const struct canvas_list *said, bool glass_changed);

/* Whether any window's pixels, or the panel's, are behind what was said. */
bool scene_has_unpainted(const struct scene *s);

/* The system's fonts by their numbers (text.h), for drawing what was said
 * into pixels. The array stays the caller's. Without them words are left out. */
void scene_set_fonts(struct scene *s, const struct canvas_font *const *fonts, uint32_t font_count);

/* Every such window's list drawn into its pixels with the canvas, on this
 * processor: for a composer about to read pixels (composing without the
 * GPU, the control that draws said windows from their pixels). How many
 * were drawn. The scene does the same by itself for a window that lies
 * under the patch a glass above it is made from. */
uint32_t scene_paint_said(struct scene *s);

/* Moves a window (its size kept); raises one to the top; closes one. */
void scene_move(struct scene *s, uint32_t id, int32_t x, int32_t y);
void scene_raise(struct scene *s, uint32_t id);
void scene_close(struct scene *s, uint32_t id);

/* Every window closed and its memory given back (a scene let go, or made
 * anew). */
void scene_close_all(struct scene *s);

/* The screen rectangle as changed (merged into the damage list), from below
 * every window: every glass over it is made again. */
void scene_damage(struct scene *s, struct canvas_rect r);

/* The same, from layer `origin` (an order index; -1 the wallpaper, the window
 * count or more: above every window, as the panel is). */
void scene_damage_from(struct scene *s, struct canvas_rect r, int32_t origin);

/* The window put under every other (a minimized one: hidden, and out of the
 * way of whoever asks which window is on top). */
void scene_lower(struct scene *s, uint32_t id);

/* What a maximized window fills: the whole screen (Matt, 2026-12-23: it may
 * cover the panel, which the Windows key brings back over it). */
struct canvas_rect scene_zoom_area(const struct scene *s);

/* Where the panel lies: under every window, on the wallpaper (windows may
 * cover it, and their glass frosts it), or above them all. Its place is
 * damaged, so the change shows at the next compose. */
void scene_set_panel_under(struct scene *s, bool under);

/* Composes every damaged rectangle into `back`, then hands each to `show`
 * and clears the damage. Returns how many there were. */
uint32_t scene_compose(struct scene *s, void (*show)(void *ctx, struct canvas_rect r), void *ctx);

/* For a composer that is not scene_compose (the GPU's, scene_list.h): every
 * stale glass is made again, as scene_compose does first, and the number of
 * damaged rectangles (`damage[]`) is returned; scene_composed forgets them
 * once they are shown. */
uint32_t scene_prepare(struct scene *s);
void scene_composed(struct scene *s);

/* For a composer that makes the glass from the patch itself (the GPU's): the
 * scene stops scaling, veiling and shaping each patch to its window on a
 * processor, which was most of what a lens cost, and keeps the patch
 * (`window.patch`, stamped by glass_stamp). Off again, every glass is made
 * anew for scene_compose. */
void scene_patches_only(struct scene *s, bool on);

/* Whether what is damaged is little and plain enough for a processor to
 * compose exactly while scene_patches_only is on: at most `most` pixels in
 * all, and every damaged rectangle wholly inside the opaque band of the
 * topmost window it touches, with nothing above it there (so nothing of a
 * window's outline, shadow or lens is in it). A key typed into a terminal
 * is such a frame; a frame on the GPU costs milliseconds before its first
 * pixel, which so small a one does not need. */
bool scene_small_and_plain(const struct scene *s, int64_t most);

/* Such a frame composed here, into the back buffer, as scene_compose does
 * but leaving the glass as it is kept; the damage is forgotten. */
uint32_t scene_compose_plain(struct scene *s, void (*show)(void *ctx, struct canvas_rect r), void *ctx);

/* Window `slot`'s `changed` parts are copied: it has none again. */
void scene_taken(struct scene *s, uint32_t slot);

/* Where window w hides everything below it: its glass between its corner
 * rows, when that is opaque; empty otherwise. */
struct canvas_rect scene_opaque_band(const struct scene *s, const struct window *w);

/* A window with its shadow around it, on the screen. */
struct canvas_rect scene_footprint(const struct window *w);

/* Whether w's surface is a program's under a tab whose shape the server
 * gives it (corners of radius r): drawn in its body only. */
bool scene_shaped_by_server(const struct window *w, int32_t r);

#endif
