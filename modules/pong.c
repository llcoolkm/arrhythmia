/* Pong: ABI-3 SD-card module, board = 8 columns x 4 rows. Not clocked.
 * Column 1 holds the left paddle (blue), column 8 the right paddle (orange); each paddle
 * is one pad tall. The white ball moves one column per step, and one row unless it moves
 * straight; it bounces off the top and bottom rows. The paddle takes the ball when the ball
 * is in the column next to it, in the paddle's row; at the next step the ball goes back.
 * A returned ball keeps its row direction. A straight ball goes back diagonally toward the
 * middle: from rows 1 and 2 down, from rows 3 and 4 up. Each return in a rally makes the
 * step one frame shorter, down to two thirds of the set step time. A ball that passes a
 * paddle scores for the other side; the score shows for 94 frames, then the next serve goes
 * toward the side that lost the point. First to 5 wins.
 * Pads: push a row to move the paddle to that row. One player (default): every pad moves
 * the left paddle and the unit plays the right paddle, one row per ball step toward the
 * ball's row. It misses one approach in four: then it stops next to the ball's row. With a
 * one-pad paddle the return follows from the ball alone, so the unit has no aim to choose.
 * Two players: columns 1-4 move the left paddle, columns 5-8 the right.
 * Macro 1: speed, 6..48 LED frames per step (default 24), clockwise faster.
 * Macro 2: players, 1 or 2. Macro 3: hit sound target track, off or 1..8 (default 1).
 * Four encoder counts change one step. A hit plays a scale degree of the target track
 * keyboard (left 0..3, right 4..7, upper row higher) at velocity 100 for 8 frames; no
 * MIDI out, no recording. The game starts paused with a blinking ball; a pad push starts
 * it. Game over: each side's points light in its colour, the winner's blink. After 47
 * frames a pad push shows a new paused board; speed, players and sound stay.
 * Release, pressure and buttons do nothing. Shift + Sample Rec remains the host exit.
 * State stays in module RAM 0x100..0x3ff; the host zeroes it before init. */
#include <stdint.h>
#include "module_common.h"
#define MOD_RAM 0x100u
#define EV_PAD 1u
#define EV_ENCODER 5u
#define WIN 5u
#define POINT_FRAMES 94u
#define OVER_FRAMES 47u
#define GATE_FRAMES 8u
enum { PAUSED, PLAYING, POINT, OVER };
struct ram {
    uint8_t idx[96];
    struct mc_notes notes;
    uint32_t rng;
    uint8_t bx, by;              /* ball column 0..7, row 0..3 */
    int8_t dx, dy;               /* dx -1 or +1; dy -1, 0 (straight) or +1 */
    uint8_t pad[2];              /* paddle row 0..3: left, right */
    uint8_t score[2];
    uint8_t period, ticks, hits, state;
    uint8_t timer, players, track, gate;  /* track 0 = no sound, 1..8 */
    uint8_t miss, winner;        /* miss: the unit misses this approach */
    int8_t encoder[3];
};
_Static_assert(sizeof(struct ram) <= 0x300u, "module RAM");

static void buttons(uint8_t *l)      /* non-pad button LEDs, docs/led-map.json, dim white */
{
    for (uint32_t i = 0; i < 224; i++) {
        uint32_t button =
            (i >= 8 && i <= 9) || (i >= 17 && i <= 19) || i == 23 || (i >= 27 && i <= 29) ||
            (i >= 32 && i <= 36) || (i >= 40 && i <= 55) || (i >= 96 && i <= 99) ||
            (i >= 104 && i <= 111) || (i >= 152 && i <= 155) || (i >= 160 && i <= 167) ||
            (i >= 178 && i <= 180) || i == 184 || (i >= 188 && i <= 190) || (i >= 192 && i <= 194) ||
            (i >= 198 && i <= 201) || (i >= 208 && i <= 223);
        if (button) l[i] = 16;
    }
}

/* Row of a ball at row y, direction *dy, after n steps, with the bounce off rows 0 and 3.
 * *dy gets the direction after the last step. */
static uint32_t row_after(int32_t y, int32_t *dy, uint32_t n)
{
    while (n--) {
        if (y + *dy < 0 || y + *dy > 3) *dy = -*dy;
        y += *dy;
    }
    return (uint32_t)y;
}

static void approach(struct ram *r)   /* the ball now moves toward the unit's paddle */
{
    r->miss = (mc_random(&r->rng) & 3u) == 0;
}

static void serve(struct ram *r, uint32_t toward_right)
{
    uint32_t v = mc_random(&r->rng);
    r->bx = toward_right ? 3 : 4;
    r->by = (uint8_t)(v & 3u);
    r->dx = toward_right ? 1 : -1;
    r->dy = (v & 4u) ? 1 : -1;
    r->hits = 0; r->ticks = 0;
    if (toward_right) approach(r);
}

static void reset(struct ram *r)
{
    r->pad[0] = r->pad[1] = 1;
    r->score[0] = r->score[1] = 0;
    r->state = PAUSED; r->timer = 0; r->winner = 0;
    serve(r, 0);
}

/* New row direction of a ball at row c, direction dy, that a paddle sends back: the same
 * direction; a straight ball goes toward the middle, from rows 0 and 1 down, from rows 2 and 3 up. */
static int32_t bounce(uint32_t c, int32_t dy)
{
    if (dy) return dy;
    return c <= 1u ? 1 : -1;
}

static void unit_move(struct ram *r)    /* one row per ball step toward its chosen row */
{
    uint32_t t = r->pad[1], want = 1;   /* ball going away: back to the middle */
    if (r->dx > 0) {
        int32_t dy = r->dy;
        uint32_t c = row_after(r->by, &dy, 6u - r->bx);  /* ball row next to the paddle */
        want = c;
        if (r->miss) want = t < c ? c - 1u : t > c ? c + 1u : c ? c - 1u : 1u;  /* stop next to it */
    }
    if (want < t) r->pad[1] = (uint8_t)(t - 1);
    else if (want > t) r->pad[1] = (uint8_t)(t + 1);
}

static void hit_sound(struct ram *r, uint32_t side, uint32_t row)
{
    if (!r->track) return;
    if (mc_note_on(&r->notes, r->track - 1u, side * 4u + 3u - row, 100)) r->gate = GATE_FRAMES;
}

static void move(struct ram *r)
{
    int32_t dy = r->dy;
    r->by = (uint8_t)row_after(r->by, &dy, 1);
    r->dy = (int8_t)dy;
    r->bx = (uint8_t)(r->bx + r->dx);
}

static void step(struct ram *r)
{
    if (r->players == 1) unit_move(r);
    uint32_t side = r->dx > 0;
    if (r->bx != (side ? 6u : 1u)) { move(r); return; }
    uint32_t c = r->by;
    if (c == r->pad[side]) {             /* the paddle takes the ball */
        r->dy = (int8_t)bounce(c, r->dy);
        r->dx = (int8_t)-r->dx;
        if (r->hits < 255) r->hits++;
        hit_sound(r, side, c);
        if (!side) approach(r);
        move(r);
        return;
    }
    move(r);                              /* into the paddle column: a point */
    uint32_t scorer = side ^ 1u;
    r->score[scorer]++;
    if (r->score[scorer] >= WIN) { r->state = OVER; r->winner = (uint8_t)scorer; r->timer = OVER_FRAMES; }
    else { r->state = POINT; r->timer = POINT_FRAMES; }
}

static void scores(struct ram *r, uint8_t *leds, uint32_t blink)
{
    for (uint32_t side = 0; side < 2; side++) {
        uint32_t dim = blink && r->winner == side;
        for (uint32_t i = 0; i < r->score[side]; i++) {
            uint32_t col = i & 3u, p = (i >> 2) * 8u + (side ? 7u - col : col);
            if (side) mc_rgb(r->idx, leds, p, dim ? 0x30 : 0xFE, dim ? 0x0C : 0x60, 0);
            else mc_rgb(r->idx, leds, p, 0, dim ? 0x20 : 0x80, dim ? 0x30 : 0xFE);
        }
    }
}

static void draw(struct ram *r, uint8_t *leds, uint32_t frame_no)
{
    mc_clear(leds);
    buttons(leds);
    if (r->state == OVER) {
        scores(r, leds, frame_no >> 4 & 1u);
    } else if (r->state == POINT) {
        scores(r, leds, 0);
        mc_rgb(r->idx, leds, r->by * 8u + r->bx, (frame_no >> 3 & 1u) ? 0xFE : 0x30, 0, 0);
    } else {
        mc_rgb(r->idx, leds, r->pad[0] * 8u, 0, 0x80, 0xFE);
        mc_rgb(r->idx, leds, r->pad[1] * 8u + 7u, 0xFE, 0x60, 0);
        uint32_t level = r->state == PAUSED && (frame_no >> 5 & 1u) ? 0x40 : 0xFE;
        mc_rgb(r->idx, leds, r->by * 8u + r->bx, level, level, level);
    }
    leds[1] = (uint8_t)(0x20u + (48u - r->period) * 4u);     /* macro 1 green: speed */
    leds[4] = r->players == 2 ? 0xFE : 0x30;                   /* macro 2 green: players */
    leds[57] = r->track ? (uint8_t)(0x10u + r->track * 0x1Cu) : 0; /* macro 3 green: sound track */
}

void init(uint8_t *leds)
{
    struct ram *r = (struct ram *)MOD_RAM;
    mc_led_table(r->idx);
    r->rng = 0x504F4E47u;
    r->period = 24; r->players = 1; r->track = 1;
    reset(r);
    draw(r, leds, 0);
}

void input(uint8_t *leds, uint32_t kind, uint32_t index, uint32_t value)
{
    struct ram *r = (struct ram *)MOD_RAM;
    if (kind == EV_ENCODER && index == 0) {
        r->period = (uint8_t)(48u - mc_encoder(&r->encoder[0], 48u - r->period, value, 0, 42));
    } else if (kind == EV_ENCODER && index == 1) {
        r->players = (uint8_t)mc_encoder(&r->encoder[1], r->players, value, 1, 2);
    } else if (kind == EV_ENCODER && index == 2) {
        uint32_t track = mc_encoder(&r->encoder[2], r->track, value, 0, 8);
        if (track != r->track) { mc_release(&r->notes); r->gate = 0; r->track = (uint8_t)track; }
    } else if (kind == EV_PAD && index < 32 && (value >> 8) == 1) {
        if (r->state == OVER) { if (!r->timer) reset(r); return; }
        if (r->state == PAUSED) { r->state = PLAYING; r->ticks = 0; }
        uint32_t side = r->players == 2 && (index & 7u) >= 4u;
        r->pad[side] = (uint8_t)(index >> 3);
    }
    (void)leds;
}

uint32_t frame(uint8_t *leds, uint32_t frame_no)
{
    struct ram *r = (struct ram *)MOD_RAM;
    if (r->gate && !--r->gate) mc_release(&r->notes);
    if (r->state == PLAYING) {
        uint32_t fast = r->hits < r->period / 3u ? r->hits : r->period / 3u;
        if (++r->ticks >= r->period - fast) { r->ticks = 0; step(r); }
    } else if (r->state == POINT) {
        if (!--r->timer) { r->state = PLAYING; serve(r, r->bx == 7); }
    } else if (r->state == OVER && r->timer) {
        r->timer--;
    }
    draw(r, leds, frame_no);
    return 1;
}
