/* eq_panel — Audio > Equalizer... (plan E4.27): a plate over the picture
 * with a switch, a button that names the preset and opens the list of VLC's
 * presets, and upright sliders for the preamp and each band. What VLC says
 * of its equalizer (bands, presets) is read once by the program and given
 * here as `eq_facts`; the sound's shape as it is set is `eq`, which the
 * program hands to VLC whenever a pointer event changed it. Pure: where the
 * parts stand, what a pointer does, the picture. */
#ifndef RIO_VLC_EQ_PANEL_H
#define RIO_VLC_EQ_PANEL_H

#include "panel.h"

#define EQ_PANEL_W 468
#define EQ_PANEL_H 236
#define EQ_BANDS 10u     /* the bands shown: VLC's equalizer has ten */
#define EQ_PRESETS 18u   /* the presets listed (three columns of six): VLC has eighteen */
#define EQ_NAME 24u
#define EQ_LABEL 12u     /* "16k" and its end, with room for any number */
#define EQ_REACH_DB 20.0f /* VLC keeps the preamp and every band within -20 and +20 dB */
#define EQ_OWN (-1)      /* the preset of a shape set by hand */
#define EQ_PREAMP 0      /* slider 0 is the preamp; slider 1 + n is band n */

struct eq_preset {
    char name[EQ_NAME];
    float preamp;
    float amp[EQ_BANDS];
};

struct eq_facts {
    uint32_t bands;
    float hz[EQ_BANDS];
    uint32_t presets;
    struct eq_preset preset[EQ_PRESETS];
};

/* The sound's shape. */
struct eq {
    bool on;
    int32_t preset; /* the preset its values are, or EQ_OWN */
    float preamp;
    float amp[EQ_BANDS];
};

enum eq_part { EQ_NOTHING, EQ_CLOSE, EQ_SWITCH, EQ_CHOOSER, EQ_PRESET, EQ_SLIDER };

struct eq_panel {
    bool open;
    bool choosing;         /* the presets' names show in the sliders' place */
    struct canvas_rect at; /* where the program put it: EQ_PANEL_W by EQ_PANEL_H */
    int32_t held;          /* the slider being dragged, or PANEL_NOT_HELD */
};

/* A band's name under its slider: "60", "310", "1k", "16k". */
void eq_band_label(char out[EQ_LABEL], float hz);

/* The shape made preset `index`'s (nothing for an index that is none). Whether it is on is not changed. */
void eq_use_preset(struct eq *e, const struct eq_facts *f, uint32_t index);

/* What is at (x, y); `index` says which slider or which preset. */
enum eq_part eq_panel_at(const struct eq_panel *p, const struct eq_facts *f, int32_t x, int32_t y, int32_t *index);

/* A pointer event at (x, y): `pressed` when the button went down with this event, `held` while it is down. The
 * switch turns the equalizer on and off; the chooser shows the presets' names and a press on one takes it; a
 * press on a slider, and a drag from there to anywhere, sets its value. Taking a preset or moving a slider turns
 * the equalizer on: a shape is set to be heard. The close box shuts the panel. Everything inside the panel is
 * the panel's. A panel that is not open takes nothing. */
struct panel_result eq_panel_pointer(struct eq_panel *p, const struct eq_facts *f, struct eq *e, int32_t x, int32_t y,
                                     bool pressed, bool held);

void eq_panel_draw(struct canvas *to, const struct canvas_font *font, const struct eq_panel *p, const struct eq_facts *f,
                   const struct eq *e);

#endif
