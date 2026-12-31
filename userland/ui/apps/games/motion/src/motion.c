#include "motion.h"

#include <string.h>

#define Q 256                /* positions are kept in 256ths of a sample */
#define FOLLOW_SHIFT 3       /* the ground goes an eighth of the way to the picture, each picture */
#define FAR_LEAST 12         /* levels from the ground that make a sample the player's, in a quiet room */
#define FAR_MOST 48          /* and in the most restless one */
#define STIR_LEAST 8         /* levels a sample changes by in one picture to count as moving, with a quiet camera */
#define STIR_NOISES 4        /* and with a noisy one: this many times the mean change of a sample from picture to picture */
#define CELL_STIR_LEAST 4    /* samples that changed in a square for something to have moved there: noise changes one here, one there */
#define COLUMN_LEAST 2       /* samples that make a column part of a body */
#define ROW_LEAST 2          /* and a row */
#define BODY_LEAST 120u      /* samples that make a body: less is a speck, a pet, a curtain */
#define REACH_UNKNOWN 10     /* columns a body may be broken by, before its width is known */
#define REACH_LEAST 6
#define REACH_MOST 40
/* Past MOTION_ABSORB_FRAMES a sample's stillness is counted every fourth picture: a byte then holds twenty-five seconds. */
#define STILL_SLOWLY 4u
#define STILL_NEAR (MOTION_ABSORB_FRAMES + (MOTION_ABSORB_NEAR_FRAMES - MOTION_ABSORB_FRAMES) / STILL_SLOWLY)
#define FLOOD (MOTION_PIXELS / 2) /* more than this far from the ground: the scene itself changed */
#define ARRIVE_MS 150        /* a body seen this long is somebody */
#define FLICKER_MS 300       /* a body unseen for less was only a flicker */
#define CALM 250             /* liveliness under this, in thousandths, is standing still */
#define LIVELY_FULL_PART 3   /* a third of the body's box changing in one picture is as lively as it gets */
#define CALM_REACH (2 * Q)   /* and the middle within this of where it has been */
#define LEAN_FULL_PERCENT 45 /* of the body's width: the middle that far from rest is a full lean */
#define LEAN_DEAD 150        /* thousandths of a full lean that are no lean: a child who stands, stands */
#define JUMP_PERCENT 9       /* of the body's height: the top that far up, quickly, is a jump */
#define JUMP_LEAST (3 * Q)
#define JUMP_QUICK (2 * Q)   /* the top went up this much in three pictures */
#define CROUCH_PERCENT 20    /* of the body's height: the top that far down is a crouch */
#define CROUCH_LEAST (5 * Q)
#define CROUCH_LATELY_MS 900 /* a jump this soon after a crouch springs from it */
#define LONG_AGO_MS 60000

static int32_t size_of(int32_t value) {
    return value < 0 ? -value : value;
}

static int32_t clamp(int32_t value, int32_t low, int32_t high) {
    return value < low ? low : (value > high ? high : value);
}

static int32_t larger(int32_t a, int32_t b) {
    return a > b ? a : b;
}

/* The first picture, and one after the whole scene changed (the camera was
 * turned, the light switched): everything is forgotten but the count of
 * jumps, and the room is watched anew. */
static void begin_with(struct motion *m, const uint8_t *luma) {
    uint32_t jumps = m->moves.jumps, frames = m->frames;
    memset(m, 0, sizeof *m);
    for (uint32_t i = 0; i < MOTION_PIXELS; i++) {
        m->ground[i] = (uint16_t)(luma[i] << 8);
        m->before[i] = luma[i];
    }
    m->moves.jumps = jumps;
    m->frames = frames;
    m->threshold = FAR_LEAST;
    m->stir = STIR_LEAST;
    m->since_crouch_ms = LONG_AGO_MS;
}

static uint32_t cell_of(uint32_t i) {
    return i / MOTION_W / MOTION_CELL * MOTION_CELLS_ACROSS + i % MOTION_W / MOTION_CELL;
}

/* The least of the squares' quiet over the square at (across, down) and the eight around it. */
static uint8_t hush_around(const struct motion *m, int32_t across, int32_t down) {
    uint8_t least = UINT8_MAX;
    for (int32_t y = larger(down - 1, 0); y <= down + 1 && y < MOTION_H / MOTION_CELL; y++) {
        for (int32_t x = larger(across - 1, 0); x <= across + 1 && x < MOTION_CELLS_ACROSS; x++) {
            uint8_t quiet = m->quiet[y * MOTION_CELLS_ACROSS + x];
            least = quiet < least ? quiet : least;
        }
    }
    return least;
}

/* For how many pictures nothing has moved in each square, and near it; how many squares something moved in just now. */
static uint32_t note_the_quiet(struct motion *m) {
    uint32_t moved = 0;
    for (uint32_t cell = 0; cell < MOTION_CELLS; cell++) {
        bool stirred = m->cell_stir[cell] >= CELL_STIR_LEAST;
        m->quiet[cell] = stirred ? 0 : (uint8_t)(m->quiet[cell] < UINT8_MAX ? m->quiet[cell] + 1u : UINT8_MAX);
        m->cell_stir[cell] = 0;
        moved += stirred ? 1u : 0u;
    }
    for (int32_t cell = 0; cell < MOTION_CELLS; cell++) {
        m->hush[cell] = hush_around(m, cell % MOTION_CELLS_ACROSS, cell / MOTION_CELLS_ACROSS);
    }
    return moved;
}

/* One sample of a room being watched taken half way into the ground; by how much it changed since the picture before. */
static int32_t take_into_the_room(struct motion *m, uint32_t i, int32_t value) {
    int32_t ground = m->ground[i], change = size_of(value - (int32_t)m->before[i]);
    if (change > m->stir) {
        m->cell_stir[cell_of(i)]++;
    }
    m->ground[i] = (uint16_t)(ground + ((value << 8) - ground) / 2);
    m->before[i] = (uint8_t)value;
    return change;
}

/* Before the room is known: each picture is taken half way into the ground,
 * and the room is known once nothing has moved in it for
 * MOTION_ROOM_QUIET_MS, or it has been watched for MOTION_ROOM_MOST_MS.
 * What counts as moving is set by how much the camera's own noise changes a
 * sample. */
static void watch_the_room(struct motion *m, const uint8_t *luma, int32_t passed) {
    int32_t changes = 0;
    for (uint32_t i = 0; i < MOTION_PIXELS; i++) {
        changes += take_into_the_room(m, i, luma[i]);
    }
    m->noise += (changes * Q / MOTION_PIXELS - m->noise) / 4;
    m->stir = larger(STIR_LEAST, STIR_NOISES * m->noise / Q);
    m->quiet_ms = note_the_quiet(m) == 0 ? m->quiet_ms + passed : 0;
    m->watching_ms += passed;
    m->moves.room_known = m->quiet_ms >= MOTION_ROOM_QUIET_MS || m->watching_ms >= MOTION_ROOM_MOST_MS;
}

/* How much brighter the whole picture is than the ground: the mean over
 * the samples nobody stood in front of in the picture before, leaving out
 * those that are suddenly far off (somebody has just stepped in front of
 * them). The light as it was when too few are left to say. */
static int32_t light_against_the_ground(const struct motion *m, const uint8_t *luma) {
    int32_t sum = 0, count = 0;
    for (uint32_t i = 0; i < MOTION_PIXELS; i++) {
        int32_t off = (int32_t)luma[i] - (int32_t)(m->ground[i] >> 8);
        if (m->fore[i] == 0 && size_of(off - m->light) <= 2 * m->threshold) {
            sum += off;
            count++;
        }
    }
    return count >= MOTION_PIXELS / 4 ? sum / count : m->light;
}

/* A sample far from the ground that did not change in this picture: its
 * count of stillness goes up, every picture at first and every fourth one
 * past MOTION_ABSORB_FRAMES. */
static uint8_t stiller(const struct motion *m, uint8_t still) {
    bool counted = still < MOTION_ABSORB_FRAMES || m->frames % STILL_SLOWLY == 0;
    return (uint8_t)(still + (counted && still < UINT8_MAX ? 1u : 0u));
}

/* Whether a sample far from the ground has been unchanged for so long that
 * it is the ground after all: sooner when nothing moves near it. */
static bool has_become_the_ground(const struct motion *m, uint32_t i, uint32_t cell) {
    bool nothing_near = m->hush[cell] >= MOTION_ABSORB_FRAMES;
    return m->still[i] >= STILL_NEAR || (nothing_near && m->still[i] >= MOTION_ABSORB_FRAMES);
}

/* Whether sample i, now `value`, is the player's: far from the ground, and
 * not unchanged for too long. The ground follows a sample that is near it. */
static bool judge(struct motion *m, uint32_t i, int32_t value, bool stirred) {
    int32_t ground = m->ground[i], off = value - (ground >> 8) - m->light;
    uint32_t cell = cell_of(i);
    m->cell_stir[cell] = (uint8_t)(m->cell_stir[cell] + (stirred ? 1u : 0u));
    if (size_of(off) <= m->threshold) {
        m->ground[i] = (uint16_t)(ground + (((value << 8) - ground) >> FOLLOW_SHIFT));
        m->still[i] = 0;
        m->rough += (uint32_t)size_of(off);
        return false;
    }
    m->still[i] = stirred ? 0 : stiller(m, m->still[i]);
    if (!has_become_the_ground(m, i, cell)) {
        return true;
    }
    m->ground[i] = (uint16_t)(value << 8);
    m->still[i] = 0;
    return false;
}

/* One row of the picture judged, sample by sample; `first` is the row's first sample. */
static void sift_row(struct motion *m, const uint8_t *row, uint32_t first) {
    for (uint32_t x = 0; x < MOTION_W; x++) {
        uint32_t i = first + x;
        int32_t value = row[x];
        bool stirred = size_of(value - m->light_step - (int32_t)m->before[i]) > m->stir;
        bool fore = judge(m, i, value, stirred);
        m->before[i] = (uint8_t)value;
        m->fore[i] = fore ? 1 : 0;
        m->column[x] = (uint16_t)(m->column[x] + (fore ? 1u : 0u));
        m->stirred[x] = (uint16_t)(m->stirred[x] + (stirred ? 1u : 0u));
        m->fore_count += fore ? 1u : 0u;
    }
}

/* How far "far from the ground" is for the next picture: further in a room
 * whose ground is restless (a noisy camera in poor light). */
static void settle_the_threshold(struct motion *m) {
    uint32_t ground_count = MOTION_PIXELS - m->fore_count;
    if (ground_count == 0) {
        return;
    }
    m->noise += ((int32_t)(m->rough * Q / ground_count) - m->noise) / 8;
    m->threshold = clamp(FAR_LEAST + 3 * m->noise / Q, FAR_LEAST, FAR_MOST);
    m->stir = larger(STIR_LEAST, m->threshold * 2 / 3);
}

/* The whole picture judged against the ground: which samples are the
 * player's, how many in each column, how many moved. */
static void sift(struct motion *m, const uint8_t *luma) {
    int32_t light = light_against_the_ground(m, luma);
    m->light_step = light - m->light;
    m->light = light;
    memset(m->column, 0, sizeof m->column);
    memset(m->stirred, 0, sizeof m->stirred);
    m->fore_count = 0;
    m->rough = 0;
    for (uint32_t y = 0; y < MOTION_H; y++) {
        sift_row(m, luma + y * MOTION_W, y * MOTION_W);
    }
    (void)note_the_quiet(m);
    settle_the_threshold(m);
}

/* ── the body ─────────────────────────────────────────────────────────── */

/* Columns a body may be broken by and still be one: its own width once
 * that is known (a player who stood still shows only their edges). */
static int32_t reach_of(const struct motion *m) {
    return m->moves.ready ? clamp(m->rest_wide / Q, REACH_LEAST, REACH_MOST) : REACH_UNKNOWN;
}

/* The fullest column from `from` to `to`, or -1 when none there is part of a body. */
static int32_t fullest_column(const struct motion *m, int32_t from, int32_t to) {
    int32_t best = -1, most = COLUMN_LEAST - 1;
    for (int32_t x = from; x <= to; x++) {
        if (m->column[x] > most) {
            most = m->column[x];
            best = x;
        }
    }
    return best;
}

/* The body's last column going from `from` by `step` (-1 left, 1 right): on
 * over gaps of no more than `reach` columns. */
static int32_t edge_from(const struct motion *m, int32_t from, int32_t step, int32_t reach) {
    int32_t edge = from, gap = 0;
    for (int32_t x = from + step; x >= 0 && x < MOTION_W && gap <= reach; x += step) {
        if (m->column[x] >= COLUMN_LEAST) {
            edge = x;
            gap = 0;
        } else {
            gap++;
        }
    }
    return edge;
}

static uint32_t row_mass(const struct motion *m, int32_t y, int32_t left, int32_t right) {
    const uint8_t *row = m->fore + y * MOTION_W;
    uint32_t mass = 0;
    for (int32_t x = left; x <= right; x++) {
        mass += row[x];
    }
    return mass;
}

/* The body's rows between its columns: its top, its foot, its mass. A body with no row is none. */
static void measure_the_rows(const struct motion *m, struct motion_body *b) {
    b->top = -1;
    for (int32_t y = 0; y < MOTION_H; y++) {
        uint32_t mass = row_mass(m, y, b->left, b->right);
        if (mass >= ROW_LEAST) {
            b->top = b->top < 0 ? y : b->top;
            b->foot = y;
            b->mass += mass;
        }
    }
    if (b->top < 0) {
        *b = (struct motion_body){0};
    }
}

/* The body in the picture just judged: around the fullest column, which is
 * looked for near the body being followed when there is one, so that a thing
 * far to one side is never taken for the player. */
static struct motion_body body_in(const struct motion *m) {
    struct motion_body b = {0};
    int32_t reach = reach_of(m), middle = m->x / Q;
    int32_t from = m->tracked ? clamp(middle - 3 * reach, 0, MOTION_W - 1) : 0;
    int32_t to = m->tracked ? clamp(middle + 3 * reach, 0, MOTION_W - 1) : MOTION_W - 1;
    int32_t peak = fullest_column(m, from, to);
    if (peak < 0) {
        return b;
    }
    b.left = edge_from(m, peak, -1, reach);
    b.right = edge_from(m, peak, 1, reach);
    for (int32_t x = b.left; x <= b.right; x++) {
        b.stir += m->stirred[x];
    }
    measure_the_rows(m, &b);
    return b;
}

static int32_t middle_of(const struct motion_body *b) {
    return (b->left + b->right + 1) * Q / 2;
}

static int32_t width_of(const struct motion_body *b) {
    return (b->right - b->left + 1) * Q;
}

static int32_t height_of(const struct motion_body *b) {
    return (b->foot - b->top + 1) * Q;
}

/* ── the moves ────────────────────────────────────────────────────────── */

/* Nobody has been seen for so long that nobody is there: where the player rested is forgotten with them. */
static void forget_the_player(struct motion *m) {
    m->moves.present = false;
    m->moves.ready = false;
    m->moves.crouch = false;
    m->tracked = false;
    m->raised = false;
    m->calm_ms = 0;
    m->settling_ms = 0;
    m->lean = 0;
}

/* Whether somebody is there: a body seen for a moment is, and one unseen for long is gone. */
static void note_who_is_there(struct motion *m, bool seen, int32_t passed) {
    if (seen) {
        m->seen_ms += passed;
        m->unseen_ms = 0;
        m->moves.present = m->moves.present || m->seen_ms >= ARRIVE_MS;
        return;
    }
    m->unseen_ms += passed;
    m->seen_ms = m->unseen_ms > FLICKER_MS ? 0 : m->seen_ms;
    if (m->unseen_ms >= MOTION_GONE_MS) {
        forget_the_player(m);
    }
}

/* A picture with no body in it: the player stands so still that they have
 * become the ground, or has left. The lean goes back to none. */
static void stand_easy(struct motion *m) {
    m->lean /= 2;
    m->lively -= m->lively / 8;
    m->moves.crouch = m->moves.crouch && m->unseen_ms <= FLICKER_MS;
}

/* How much of the body moved, taken up quickly and let go slowly. */
static void feel_the_liveliness(struct motion *m, const struct motion_body *b) {
    int32_t full = larger(width_of(b) / Q * (height_of(b) / Q) / LIVELY_FULL_PART, 1);
    int32_t part = clamp((int32_t)(b->stir * 1000u / (uint32_t)full), 0, 1000);
    m->lively += part > m->lively ? (part - m->lively) / 2 : (part - m->lively) / 16;
}

/* The body's middle and top followed, each half way a picture, so that one picture's error is not a move. */
static void follow_the_body(struct motion *m, const struct motion_body *b) {
    int32_t middle = middle_of(b), top = b->top * Q;
    if (!m->tracked) {
        m->x = middle;
        m->top = top;
        m->top_trail[0] = m->top_trail[1] = m->top_trail[2] = top;
        m->tracked = true;
    }
    m->x += (middle - m->x) / 2;
    m->top += (top - m->top) / 2;
    memmove(m->top_trail + 1, m->top_trail, 3 * sizeof m->top_trail[0]);
    m->top_trail[0] = m->top;
    feel_the_liveliness(m, b);
}

static void rest_here(struct motion *m, const struct motion_body *b) {
    m->rest_x = m->x;
    m->rest_top = m->top;
    m->rest_wide = width_of(b);
    m->rest_tall = height_of(b);
    m->raised = false;
    m->moves.ready = true;
}

/* Before the rest is known: it is where the player first stands still for
 * MOTION_SETTLE_MS; a player who never stands still rests where they are
 * after MOTION_SETTLE_MOST_MS. */
static void settle(struct motion *m, const struct motion_body *b, int32_t passed) {
    bool calm = m->lively < CALM && size_of(middle_of(b) - m->x) < CALM_REACH;
    m->calm_ms = calm ? m->calm_ms + passed : 0;
    m->settling_ms += passed;
    if (!m->moves.present) {
        return;
    }
    if (m->calm_ms >= MOTION_SETTLE_MS || m->settling_ms >= MOTION_SETTLE_MOST_MS) {
        rest_here(m, b);
    }
}

/* The lean: the middle against where it rests, in body widths, mirrored (the
 * camera's right is the player's own left), nothing inside the dead zone,
 * and half way to it a picture. */
static void read_the_lean(struct motion *m) {
    int32_t full = larger(m->rest_wide * LEAN_FULL_PERCENT / 100, Q);
    int32_t raw = clamp(-(m->x - m->rest_x) * 1000 / full, -1000, 1000);
    int32_t beyond = size_of(raw) - LEAN_DEAD;
    int32_t aim = beyond <= 0 ? 0 : (raw < 0 ? -1 : 1) * beyond * 1000 / (1000 - LEAN_DEAD);
    m->lean = (m->lean + aim) / 2;
}

/* How big a jump is, in thousandths: by how far over the least the top went, how lively the player is, and a crouch just before. */
static int32_t spring_of(const struct motion *m, int32_t rise, int32_t need) {
    int32_t from_a_crouch = m->since_crouch_ms < CROUCH_LATELY_MS ? 500 : 0;
    return clamp((rise - need) * 500 / need + m->lively / 2 + from_a_crouch, 0, 1000);
}

/* A jump: the top well above where it rests, having gone up quickly. It is
 * one jump until the top has come most of the way down again. */
static void read_the_jump(struct motion *m) {
    int32_t rise = m->rest_top - m->top;
    int32_t need = larger(m->rest_tall * JUMP_PERCENT / 100, JUMP_LEAST);
    bool quick = m->top_trail[3] - m->top >= JUMP_QUICK;
    if (m->raised) {
        m->raised = rise >= need / 2;
        return;
    }
    if (rise < need || !quick) {
        return;
    }
    m->raised = true;
    m->moves.jumps++;
    m->moves.spring = (float)spring_of(m, rise, need) / 1000.0f;
}

/* A crouch: the top well under where it rests; over when it is half way back. */
static void read_the_crouch(struct motion *m, int32_t passed) {
    int32_t drop = m->top - m->rest_top;
    int32_t deep = larger(m->rest_tall * CROUCH_PERCENT / 100, CROUCH_LEAST);
    m->moves.crouch = m->moves.crouch ? drop > deep / 2 : drop > deep;
    m->since_crouch_ms = m->moves.crouch ? 0 : clamp(m->since_crouch_ms + passed, 0, LONG_AGO_MS);
}

/* Where the body rests follows where it is, slowly, while it neither jumps
 * nor crouches: a player who stepped aside, or nearer, rests there in a while. */
static void let_the_rest_follow(struct motion *m, const struct motion_body *b) {
    if (m->raised || m->moves.crouch) {
        return;
    }
    m->rest_x += (m->x - m->rest_x) / 256;
    m->rest_top += (m->top - m->rest_top) / 128;
    if (m->lean == 0 && m->lively < CALM) {
        m->rest_wide += (width_of(b) - m->rest_wide) / 128;
        m->rest_tall += (height_of(b) - m->rest_tall) / 128;
    }
}

/* What the player does, from the body in this picture; `passed` milliseconds since the picture before. */
static void read_the_moves(struct motion *m, int32_t passed) {
    const struct motion_body *b = &m->body;
    bool seen = b->mass >= BODY_LEAST;
    note_who_is_there(m, seen, passed);
    if (!seen) {
        stand_easy(m);
    } else {
        follow_the_body(m, b);
    }
    if (seen && !m->moves.ready) {
        settle(m, b, passed);
    } else if (seen) {
        read_the_lean(m);
        read_the_jump(m);
        read_the_crouch(m, passed);
        let_the_rest_follow(m, b);
    }
    m->moves.lean = (float)m->lean / 1000.0f;
    m->moves.lively = (float)m->lively / 1000.0f;
}

/* The outline for a game to show: every sample far from the ground, as a mirror shows it. */
static void draw_the_outline(struct motion *m) {
    memset(m->outline, 0, sizeof m->outline);
    for (uint32_t i = 0; i < MOTION_PIXELS; i++) {
        uint32_t mirrored = i - i % MOTION_W + (MOTION_W - 1u - i % MOTION_W);
        if (m->fore[i] != 0) {
            m->outline[mirrored >> 3] = (uint8_t)(m->outline[mirrored >> 3] | (1u << (mirrored & 7u)));
        }
    }
}

/* The milliseconds since the picture before, a long wait counted as MOTION_GAP_MOST_MS; none before the first. */
static int32_t time_passed(const struct motion *m, int64_t at_ms) {
    int64_t passed = m->frames == 0 ? 0 : at_ms - m->last_ms;
    return (int32_t)(passed > MOTION_GAP_MOST_MS ? MOTION_GAP_MOST_MS : passed);
}

void motion_begin(struct motion *m) {
    if (m != NULL) {
        memset(m, 0, sizeof *m);
    }
}

bool motion_frame(struct motion *m, const uint8_t *luma, size_t bytes, int64_t at_ms) {
    int32_t passed;
    if (m == NULL || luma == NULL || bytes != MOTION_PIXELS || (m->frames != 0 && at_ms < m->last_ms)) {
        return false;
    }
    passed = time_passed(m, at_ms);
    if (m->frames != 0 && m->moves.room_known) {
        sift(m, luma);
    } else if (m->frames != 0) {
        watch_the_room(m, luma, passed);
    }
    if (m->frames == 0 || m->fore_count > FLOOD) {
        begin_with(m, luma);
    }
    m->frames++;
    m->last_ms = at_ms;
    m->body = body_in(m);
    read_the_moves(m, passed);
    draw_the_outline(m);
    return true;
}

bool motion_outline_at(const uint8_t *outline, int32_t x, int32_t y) {
    uint32_t bit;
    if (outline == NULL || x < 0 || x >= MOTION_W || y < 0 || y >= MOTION_H) {
        return false;
    }
    bit = (uint32_t)(y * MOTION_W + x);
    return (outline[bit >> 3] >> (bit & 7u) & 1u) != 0;
}

struct motion_body motion_body_seen(const struct motion *m) {
    return m != NULL ? m->body : (struct motion_body){0};
}
