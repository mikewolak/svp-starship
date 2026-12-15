/*
 * stars.c -- the star field of the SVP starship cartridge: flying into a field of STARS stars that turns about the
 * line of flight.  Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * The field, in integers for the 68000, drawn as sprites:
 *   - a star is born at x, y in -1024..1023 and a depth of 1024 (at the start anywhere from 48 to 1024);
 *   - its depth falls by the star speed each step (cruise 5 units a frame, 300 a second at 60 frames a second);
 *   - the field turns about the line of flight by the angle `turn` (radians Q14) given each step, as the circle step
 *     x -= y turn, y += x turn (positions held in 1/16 units);
 *   - the view sweeps by sweep_x, sweep_y (pixels Q8 a step) across the screen at every depth: x and y grow by
 *     sweep z / 1600 and sweep z / 1493 (1/16 units), through the factors kx, ky of the 17 depth bands z >> 6
 *     (centre 64 band + 32: x 41 / 64, y 44 / 64 of it, applied as sweep k / 1024), so a turn or a climb of the view
 *     moves stars near and far alike;
 *   - the projection divides by the depth on the 4:3 screen: x/z from -1.6 to 1.6 across the 320 pixels and from
 *     -1.2 to 1.2 down the 224 lines, through the tables FX[z] = round(100 x 1024 / z) and
 *     FY[z] = round(93.33 x 1024 / z);
 *   - a star leaving the screen or closer than 48 is born again far away.
 * Each star keeps its screen position of the step before.  Its motion on the screen since then, (dx, dy), is what is
 * drawn: with m = max(|dx|, |dy|) of mmin pixels or less (2 plus the larger sweep component in whole pixels, so the
 * sweep of a turn alone leaves dots) or no position before (just born) a dot: near stars (depth
 * under 300) 3 rows of 4 pixels and white, the middle ring (under 600) 2 rows of 2 and light grey, the far ones 1 row
 * of 2 and grey (patterns STAR_PAT + 2, + 1, + 0).  Otherwise a streak along (dx, dy), its head on the star: a short
 * one (12 pixels, 2 x 2 cells) when m is under 12, else a long one (28 pixels, 4 x 4 cells), grey at the tail, light
 * grey in the middle and white at the head.  The direction, in 16 steps of 22.5 degrees, comes from (dx, dy) halved
 * until m is 7 or less, as the cell (dy + 8, dx + 8) of the 16 x 16 table DIR (the direction of each cell's centre,
 * from its angle in 64 steps).  So a star's streak follows its real path on the screen: the flight, the turn of the
 * field and the sweep alike.
 * All stars: palette line 2, low priority, under the ship's window.
 * The random numbers: the xorshift generator rnd ^= rnd << 13, rnd ^= rnd >> 17, rnd ^= rnd << 5 (shifts only).
 * The per-star work of a step is cart/starloop.s (stars_loop, 68000 assembly); the C stars_loop here is its
 * reference, the same arithmetic, built in place of it with STARS_C defined.  A star that must be born again is marked
 * by the loop with depth 0x7FFF and its sprite hidden; stars_step then gives it a new place.
 */
#include <stddef.h>
#include "stars.h"
#include "scene.h"

#define VDP_DATA   (*(volatile uint16_t *)0xC00000)
#define VDP_CTRL32 (*(volatile uint32_t *)0xC00004)

#define STAR_FAR   1024
#define STAR_NEAR  48
#define SCR_W      320
#define SCR_H      224
#define REBORN     0x7FFF
#define NO_POS     0x7FFF

/* one star: position in 1/16 units, depth, screen position of the step before (NO_POS: none) */
struct star { int16_t x, y, z, px, py, pad; };

/* the step's constants for stars_loop; the offsets are fixed by cart/starloop.s */
struct star_ctx {
    int16_t tx[17], ty[17];        /* 0, 34: sweep of each depth band z >> 6, 1/16 units */
    uint8_t dir[256];              /* 68: direction (0..15) x 2 of the cell 16 (dy + 8) + dx + 8 */
    int16_t dz, turn, cx, cy;      /* 324, 326, 328, 330 */
    const int16_t *fx, *fy;        /* 332, 336 */
    const int16_t *hs, *hl;        /* 340, 344: streak tables, short and long: head x, head y, sprite word, 16 each */
    int16_t mmin;                  /* 348: the most motion drawn as a dot, pixels */
};
typedef char ctx_layout[(offsetof(struct star_ctx, ty) == 34 && offsetof(struct star_ctx, dir) == 68 &&
                         offsetof(struct star_ctx, dz) == 324 && offsetof(struct star_ctx, cx) == 328 &&
                         offsetof(struct star_ctx, fx) == 332 && offsetof(struct star_ctx, hl) == 344 &&
                         offsetof(struct star_ctx, mmin) == 348 &&
                         sizeof(struct star) == 12) ? 1 : -1];

void stars_loop(struct star *st, uint16_t *s, unsigned n, const struct star_ctx *c);

static struct star st[STARS];
static int16_t fx[STAR_FAR + 1], fy[STAR_FAR + 1];
static int16_t kx[17], ky[17];                /* sweep factors of the depth bands z >> 6 */
static int16_t streak_tab[2][48];             /* per class: head x [16], head y [16], sprite word [16] */
static struct star_ctx ctx;
static uint32_t rnd = 0x2545F491u;

static uint32_t star_rand(void) { rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5; return rnd; }

static void star_new(unsigned i, int16_t z)
{
    struct star *p = &st[i];
    p->x = (int16_t)(((int32_t)(star_rand() & 2047u) - 1024) * 16);
    p->y = (int16_t)(((int32_t)(star_rand() & 2047u) - 1024) * 16);
    p->z = z;
    p->px = NO_POS;
}

/* angle of (x, y) (y down) in 64 steps a turn: the octant by signs and |y| > |x|, then 8 sectors of 5.625 degrees
 * within it by tan(5.625 k) for k = 1..7 (x 1000: 98, 199, 303, 414, 535, 668, 821) */
static unsigned angle64(int16_t x, int16_t y)
{
    static const int16_t tn[7] = { 98, 199, 303, 414, 535, 668, 821 };
    int16_t ax = (int16_t)(x < 0 ? -x : x), ay = (int16_t)(y < 0 ? -y : y), lo = ay, hi = ax;
    unsigned s = 0, a;
    if (ay > ax) { lo = ax; hi = ay; }
    while (s < 7u && (int32_t)lo * 1000 >= (int32_t)hi * tn[s]) s++;
    a = ay > ax ? 16u - s : s;                 /* 0..16 within the first quadrant */
    if (x < 0) a = 32u - a;
    if (y < 0) a = 64u - a;
    return a & 63u;
}

static void streak(unsigned c, unsigned d)
{
    static uint32_t rows[32][4];   /* 32 x 32 pixels, 8 a word */
    unsigned n = c ? 32u : 16u, len = c ? 28u : 12u, i, cx, cy;
    int32_t ux = scene_fsin((uint16_t)(d * 4096u + 16384u)), uy = scene_fsin((uint16_t)(d * 4096u));
    int32_t hx = (int32_t)(n / 2u) * 256 + (ux * (int32_t)len) / 128, hy = (int32_t)(n / 2u) * 256 + (uy * (int32_t)len) / 128;
    for (i = 0; i < 32u; i++) rows[i][0] = rows[i][1] = rows[i][2] = rows[i][3] = 0;
    for (i = 0; i <= 2u * len; i++) {          /* half-pixel steps from the head back to the tail */
        int32_t px = (hx - (ux * (int32_t)i) / 128 + 128) >> 8, py = (hy - (uy * (int32_t)i) / 128 + 128) >> 8;
        uint32_t col = i < (2u * len) / 3u ? 3u : i < (4u * len) / 3u ? 2u : 1u, sh;
        if (px < 0 || py < 0 || px >= (int32_t)n || py >= (int32_t)n) continue;
        sh = 28u - 4u * ((uint32_t)px & 7u);
        if (((rows[py][px >> 3] >> sh) & 15u) < col) rows[py][px >> 3] = (rows[py][px >> 3] & ~(15u << sh)) | (col << sh);
    }
    streak_tab[c][d] = (int16_t)((hx + 128) >> 8);
    streak_tab[c][16u + d] = (int16_t)((hy + 128) >> 8);
    streak_tab[c][32u + d] = (int16_t)(0x4000u | (c ? STREAK_PAT + 64u + 16u * d : STREAK_PAT + 4u * d));
    for (cx = 0; cx < n / 8u; cx++)
        for (cy = 0; cy < n / 8u; cy++)
            for (i = 0; i < 8u; i++) {
                uint32_t w = rows[8u * cy + i][cx];
                VDP_DATA = (uint16_t)(w >> 16);
                VDP_DATA = (uint16_t)w;
            }
}

void stars_init(void)
{
    unsigned i, d;
    for (i = STAR_NEAR; i <= STAR_FAR; i++) {
        fx[i] = (int16_t)((102400u + i / 2u) / i);
        fy[i] = (int16_t)((95573u + i / 2u) / i);
    }
    for (i = 0; i < 17u; i++) {                /* depth 64 i + 32: x 41 / 64, y 44 / 64 */
        kx[i] = (int16_t)(((64u * i + 32u) * 41u + 32u) / 64u);
        ky[i] = (int16_t)(((64u * i + 32u) * 44u + 32u) / 64u);
    }
    for (i = 0; i < 256u; i++)                 /* cell centre: (2 (dx + 8) - 15, 2 (dy + 8) - 15) / 2 */
        ctx.dir[i] = (uint8_t)((((angle64((int16_t)(2 * (int)(i & 15u) - 15), (int16_t)(2 * (int)(i >> 4) - 15)) + 2u)
                                 >> 2) & 15u) * 2u);
    VDP_CTRL32 = 0x40000000u | ((STREAK_PAT * 32u & 0x3FFFu) << 16) | (STREAK_PAT * 32u >> 14);
    for (d = 0; d < 16u; d++) streak(0, d);
    for (d = 0; d < 16u; d++) streak(1, d);
    ctx.fx = fx; ctx.fy = fy; ctx.hs = streak_tab[0]; ctx.hl = streak_tab[1];
    for (i = 0; i < STARS; i++) star_new(i, (int16_t)(STAR_NEAR + (int16_t)(star_rand() % 977u)));
}

#ifdef STARS_C
/* the reference of cart/starloop.s: x >> 14 and x >> 10 of 32-bit products as (x << 2) >> 16 and (x << 6) >> 16 */
void stars_loop(struct star *p, uint16_t *s, unsigned n, const struct star_ctx *c)
{
    for (; n; n--, p++, s += 4) {
        int16_t z = (int16_t)(p->z - c->dz), x, y, sx, sy, dx, dy, m, ax, ay;
        p->z = z;
        if (z < STAR_NEAR) { p->z = REBORN; s[0] = 0; continue; }
        x = (int16_t)(p->x - (int16_t)(((int32_t)p->y * c->turn) >> 14));
        y = (int16_t)(p->y + (int16_t)(((int32_t)x * c->turn) >> 14));
        x = (int16_t)(x + c->tx[z >> 6]);
        y = (int16_t)(y + c->ty[z >> 6]);
        p->x = x; p->y = y;
        sx = (int16_t)(c->cx + (int16_t)(((int32_t)(int16_t)(x >> 4) * c->fx[z]) >> 10));
        if ((uint16_t)sx >= SCR_W - 3) { p->z = REBORN; s[0] = 0; continue; }
        sy = (int16_t)(c->cy + (int16_t)(((int32_t)(int16_t)(y >> 4) * c->fy[z]) >> 10));
        if ((uint16_t)sy >= SCR_H - 3) { p->z = REBORN; s[0] = 0; continue; }
        dx = (int16_t)(sx - p->px);
        dy = (int16_t)(sy - p->py);
        m = 0;
        if (p->px != NO_POS) {
            ax = dx < 0 ? (int16_t)-dx : dx;
            ay = dy < 0 ? (int16_t)-dy : dy;
            m = ax > ay ? ax : ay;
        }
        p->px = sx; p->py = sy;
        if (m <= c->mmin) {
            s[0] = (uint16_t)(128 + sy);
            s[1] &= 0x7Fu;
            s[2] = (uint16_t)(0x4000u | (STAR_PAT + (z < 300 ? 2u : z < 600 ? 1u : 0u)));
            s[3] = (uint16_t)(128 + sx);
        } else {
            const int16_t *t = m < 12 ? c->hs : c->hl;
            int16_t k = m;
            unsigned d;
            while (k > 7) { k = (int16_t)(k >> 1); dx = (int16_t)(dx >> 1); dy = (int16_t)(dy >> 1); }
            d = c->dir[(unsigned)(dy + 8) * 16u + (unsigned)(dx + 8)] >> 1;
            s[0] = (uint16_t)(128 + sy - t[16u + d]);
            s[1] = (uint16_t)((s[1] & 0x7Fu) | (m < 12 ? 0x0500u : 0x0F00u));
            s[2] = (uint16_t)t[32u + d];
            s[3] = (uint16_t)(128 + sx - t[d]);
        }
    }
}
#endif

void stars_step(unsigned frames, int32_t speed, int16_t turn, int16_t sweep_x, int16_t sweep_y, uint16_t *sat,
                unsigned first, void (*poll)(void))
{
    unsigned i, h = STARS / 2u;
    ctx.dz = (int16_t)((speed * (int32_t)frames) >> 8);
    ctx.turn = turn;
    ctx.cx = SCR_W / 2;
    ctx.cy = SCR_H / 2;
    {                                          /* a streak needs more motion than the sweep alone */
        int16_t ax = sweep_x < 0 ? (int16_t)-sweep_x : sweep_x, ay = sweep_y < 0 ? (int16_t)-sweep_y : sweep_y;
        ctx.mmin = (int16_t)(2 + ((ax > ay ? ax : ay) >> 8));
    }
    for (i = 0; i < 17u; i++) {
        ctx.tx[i] = (int16_t)(((int32_t)sweep_x * kx[i]) >> 10);
        ctx.ty[i] = (int16_t)(((int32_t)sweep_y * ky[i]) >> 10);
    }
    stars_loop(st, sat + 4u * first, h, &ctx);
    poll();
    stars_loop(st + h, sat + 4u * (first + h), STARS - h, &ctx);
    for (i = 0; i < STARS; i++)
        if (st[i].z == REBORN) star_new(i, STAR_FAR);
}
