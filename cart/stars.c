/*
 * stars.c -- the star field of the SVP starship cartridge: flying into a field of STARS stars that turns about the
 * line of flight.  Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * The field, in integers for the 68000, drawn as sprites:
 *   - a star is born at x, y in -1024..1023 and a depth of 1024 (at the start anywhere from 48 to 1024);
 *   - its depth falls by the star speed each frame (cruise 5 units, 300 a second at 60 frames a second);
 *   - the field turns about the line of flight by the circle step x -= y / 256, y += x / 256 a frame (positions
 *     held in 1/16 units), 1/256 radian a frame, a turn in about 1,608 frames (27 s);
 *   - the projection divides by the depth on the 4:3 screen: x/z from -1.6 to 1.6 across the 320 pixels and from
 *     -1.2 to 1.2 down the 224 lines, through the tables FX[z] = round(100 x 1024 / z) and
 *     FY[z] = round(93.33 x 1024 / z);
 *   - a star leaving the screen or closer than 48 is born again far away.
 * A star whose streak length m = max(|rx|, |ry|) (FX[z] - FX[z + TRAIL x speed]) / 1024 (pixels; rx, ry the turned
 * position; z + TRAIL x speed, at most 1024, its depth TRAIL frames of flight ago) is 2 or less is a dot: near
 * stars (depth under 300) 3 rows of 4 pixels and white, the middle ring (under 600) 2 rows of 2 and light grey, the
 * far ones 1 row of 2 and grey (patterns STAR_PAT + 2, + 1, + 0).
 * Otherwise it is a streak from tail to head, pointing away from the centre: the angle of the star's (x, y), found
 * in 64 steps at its birth, plus the turn of the field, in 16 steps of 22.5 degrees; a short streak (12 pixels,
 * 2 x 2 cells) when m is under 12, else a long one (28 pixels, 4 x 4
 * cells); the streak is grey at the tail, light grey in the middle and white at the head, and the sprite is placed
 * so that the head of its line falls on the star.  All stars: palette line 2, low priority, under the ship's window.
 * The random numbers: the xorshift generator rnd ^= rnd << 13, rnd ^= rnd >> 17, rnd ^= rnd << 5 (shifts only).
 */
#include "stars.h"
#include "scene.h"

#define VDP_DATA   (*(volatile uint16_t *)0xC00000)
#define VDP_CTRL32 (*(volatile uint32_t *)0xC00004)

#define STAR_FAR   1024
#define STAR_NEAR  48
#define STAR_TURN  41              /* phase steps a frame of the turn, 65536 a turn: 1/256 radian */
#define TRAIL      2
#define SCR_W      320
#define SCR_H      224

static int16_t st_x[STARS], st_y[STARS], st_z[STARS];
static uint16_t st_a[STARS];                   /* angle of (x, y) at birth (65536 a turn) less the phase then */
static int16_t fx[STAR_FAR + 1], fy[STAR_FAR + 1];
static uint8_t head_x[2][16], head_y[2][16];   /* head of the line in each streak sprite */
static uint32_t rnd = 0x2545F491u;
static uint16_t phase;

static uint8_t angle64(int16_t x, int16_t y);

static uint32_t star_rand(void) { rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5; return rnd; }

static void star_new(unsigned i, int16_t z)
{
    st_x[i] = (int16_t)(((int32_t)(star_rand() & 2047u) - 1024) * 16);
    st_y[i] = (int16_t)(((int32_t)(star_rand() & 2047u) - 1024) * 16);
    st_z[i] = z;
    st_a[i] = (uint16_t)((unsigned)angle64(st_x[i], st_y[i]) * 1024u - phase);
}

/* streak sprite of class c (0: 2 x 2 cells, line 12; 1: 4 x 4 cells, line 28) in direction d (angle 22.5 d degrees,
 * x right, y down), written to VRAM at the current address: cells column by column */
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
    head_x[c][d] = (uint8_t)((hx + 128) >> 8);
    head_y[c][d] = (uint8_t)((hy + 128) >> 8);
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
    VDP_CTRL32 = 0x40000000u | ((STREAK_PAT * 32u & 0x3FFFu) << 16) | (STREAK_PAT * 32u >> 14);
    for (d = 0; d < 16u; d++) streak(0, d);
    for (d = 0; d < 16u; d++) streak(1, d);
    for (i = 0; i < STARS; i++) star_new(i, (int16_t)(STAR_NEAR + (int16_t)(star_rand() % 977u)));
}

/* angle of (x, y) (y down) in 64 steps a turn: the octant by signs and |y| > |x|, then 8 sectors of 5.625 degrees
 * within it by tan(5.625 k) for k = 1..7 (x 1000: 98, 199, 303, 414, 535, 668, 821) */
static uint8_t angle64(int16_t x, int16_t y)
{
    static const int16_t tn[7] = { 98, 199, 303, 414, 535, 668, 821 };
    int16_t ax = (int16_t)(x < 0 ? -x : x), ay = (int16_t)(y < 0 ? -y : y), lo = ay, hi = ax;
    unsigned s = 0, a;
    if (ay > ax) { lo = ax; hi = ay; }
    {                                          /* binary search: s = the number of k with lo / hi >= tan */
        int32_t l = (int32_t)lo * 1000;
        if (l >= (int32_t)hi * tn[3]) s = 4;
        if (l >= (int32_t)hi * tn[s + 1u]) s += 2;
        if (l >= (int32_t)hi * tn[s]) s += 1;
    }
    a = ay > ax ? 16u - s : s;                 /* 0..16 within the first quadrant */
    if (x < 0) a = 32u - a;
    if (y < 0) a = 64u - a;
    return (uint8_t)(a & 63u);
}

void stars_step(unsigned frames, int32_t speed, uint16_t *sat, unsigned first, void (*poll)(void))
{
    int16_t dz = (int16_t)((speed * (int32_t)frames) >> 8), tz_add = (int16_t)((speed * TRAIL) >> 8);
    unsigned i, f;
    int16_t *px = st_x, *py = st_y, *pz = st_z;
    uint16_t *s = sat + 4u * first;
    phase = (uint16_t)(phase + STAR_TURN * frames);
    for (i = 0; i < STARS; i++, px++, py++, pz++, s += 4) {
        int16_t x = *px, y = *py, z, tz, rx, ry, sx, sy, mr, ay;
        unsigned m;
        if ((i & 15u) == 15u) poll();
        for (f = 0; f < frames; f++) { x = (int16_t)(x - (y >> 8)); y = (int16_t)(y + (x >> 8)); }
        *px = x; *py = y;
        z = (int16_t)(*pz - dz);
        *pz = z;
        if (z < STAR_NEAR) { star_new(i, STAR_FAR); s[0] = 0; continue; }
        rx = (int16_t)(x >> 4);
        ry = (int16_t)(y >> 4);
        sx = (int16_t)(SCR_W / 2 + (int16_t)(((int32_t)rx * fx[z]) >> 10));
        if ((uint16_t)sx >= SCR_W - 3) { star_new(i, STAR_FAR); s[0] = 0; continue; }   /* off the screen */
        sy = (int16_t)(SCR_H / 2 + (int16_t)(((int32_t)ry * fy[z]) >> 10));
        if ((uint16_t)sy >= SCR_H - 3) { star_new(i, STAR_FAR); s[0] = 0; continue; }
        tz = (int16_t)(z + tz_add);
        if (tz > STAR_FAR) tz = STAR_FAR;
        mr = rx < 0 ? (int16_t)-rx : rx;
        ay = ry < 0 ? (int16_t)-ry : ry;
        if (ay > mr) mr = ay;
        m = (uint16_t)(((int32_t)mr * (int16_t)(fx[z] - fx[tz])) >> 10);   /* streak length, pixels */
        if (m <= 2u) {
            s[0] = (uint16_t)(128 + sy);
            s[1] &= 0x7Fu;
            s[2] = (uint16_t)(0x4000u | (STAR_PAT + (z < 300 ? 2u : z < 600 ? 1u : 0u)));
            s[3] = (uint16_t)(128 + sx);
        } else {
            unsigned d = (uint16_t)(st_a[i] + phase + 2048u) >> 12;
            if (m < 12u) {
                s[0] = (uint16_t)(128 + sy - head_y[0][d]);
                s[1] = (uint16_t)((s[1] & 0x7Fu) | 0x0500u);
                s[2] = (uint16_t)(0x4000u | (STREAK_PAT + 4u * d));
                s[3] = (uint16_t)(128 + sx - head_x[0][d]);
            } else {
                s[0] = (uint16_t)(128 + sy - head_y[1][d]);
                s[1] = (uint16_t)((s[1] & 0x7Fu) | 0x0F00u);
                s[2] = (uint16_t)(0x4000u | (STREAK_PAT + 64u + 16u * d));
                s[3] = (uint16_t)(128 + sx - head_x[1][d]);
            }
        }
    }
}
