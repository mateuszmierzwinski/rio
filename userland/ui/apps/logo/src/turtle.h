/* turtle: where the turtle is, which way it faces, its pen, and the list of
 * everything it drew. The field's middle is (0, 0), x grows to the right and
 * y upwards; a heading of 0 faces up and grows clockwise, in degrees.
 *
 * The list is the caller's memory and is bounded: when it is full nothing
 * more is added and the move says so (the run is then stopped with a
 * message; nothing drawn before is dropped). A step is clamped to
 * TURTLE_STEP_MAX and the turtle never leaves TURTLE_REACH from the middle,
 * so no number a child types makes a coordinate that is not a number. Pure. */
#ifndef RIO_LOGO_TURTLE_H
#define RIO_LOGO_TURTLE_H

#include <stdbool.h>
#include <stdint.h>

#define TURTLE_SEGMENTS_MAX 20000u
#define TURTLE_STEP_MAX 10000.0
#define TURTLE_REACH 20000.0
#define TURTLE_PEN_MAX 20

enum turtle_mark { MARK_LINE = 0, MARK_FILL = 1 };

/* One thing drawn: a line from (x1, y1) to (x2, y2), or colour poured at (x1, y1). */
struct turtle_segment {
    float x1, y1, x2, y2;
    uint32_t colour; /* 0xRRGGBB */
    uint8_t size;    /* the pen's thickness */
    uint8_t mark;    /* an enum turtle_mark */
};

struct turtle {
    double x, y, heading;
    bool pen_down, shown;
    uint32_t colour;
    uint8_t size;
    struct turtle_segment *segment;
    uint32_t segments, room;
    uint32_t wiped; /* counts every time the field was wiped: what shows it then starts again */
};

/* A turtle at home with a black pen down, drawing into `room` segments of the caller's. */
void turtle_begin(struct turtle *t, struct turtle_segment *segment, uint32_t room);

/* Ahead by `distance` steps (behind for less than 0), drawing if the pen is
 * down. False when the line found no room in the list; the turtle moved all
 * the same. A distance that is not a number moves nothing. */
bool turtle_forward(struct turtle *t, double distance);

/* To the right by `degrees` (left for less than 0). */
void turtle_turn(struct turtle *t, double degrees);
void turtle_face(struct turtle *t, double heading);

/* Straight to a place, drawing if the pen is down. False when the line found no room. */
bool turtle_go(struct turtle *t, double x, double y);

/* Home: the middle, facing up, drawing the way there if the pen is down. */
bool turtle_home(struct turtle *t);

/* Everything drawn forgotten; the turtle stays. */
void turtle_clean(struct turtle *t);

/* Colour poured where the turtle stands. False when the list is full. */
bool turtle_fill(struct turtle *t);

/* The pen's thickness, kept between 1 and TURTLE_PEN_MAX. */
void turtle_pen_size(struct turtle *t, double size);

#endif
