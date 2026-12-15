/*
 * stars.c -- the star field of the SVP starship cartridge: flying into a field of STARS stars that turns about the
 * line of flight.  Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * The field, in integers for the 68000, drawn as sprites:
 *   - a star is born at x, y in -1024..1023 and a depth of 1024 (at the start anywhere from 48 to 1024);
 *   - its depth falls by STAR_SPEED a frame (300 units a second at 60 frames a second);
 *   - the field turns about the line of flight, once every 65536 / STAR_TURN frames;
 *   - the projection divides by the depth on the 4:3 screen: x/z from -1.6 to 1.6 across the 320 pixels and from
 *     -1.2 to 1.2 down the 224 lines, through the tables FX[z] = round(100 x 1024 / z), FY[z] = round(93.33 x 1024 / z);
 *   - a star leaving the screen or closer than 48 is born again far away;
 *   - near stars (depth under 300) are 3 rows of 4 pixels and white, the middle ring (under 600) 2 rows of 2 and light
 *     grey, the far ones 1 row of 2 and grey: sprite patterns STAR_PAT + 2, + 1, + 0, palette line 2, low priority,
 *     so the ship's window (plane A, high priority) covers them.
 * The random numbers: rnd = rnd x 1103515245 + 12345, the value rnd >> 8.
 */
#include "stars.h"
#include "scene.h"

#define STAR_SPEED 5
#define STAR_FAR   1024
#define STAR_NEAR  48
#define STAR_TURN  68              /* phase steps a frame, 65536 a turn: 964 frames, 16 s */
#define SCR_W      320
#define SCR_H      224

static int16_t st_x[STARS], st_y[STARS], st_z[STARS];
static int16_t fx[STAR_FAR + 1], fy[STAR_FAR + 1];
static uint32_t rnd = 0x2545F491u;
static uint16_t phase;

static uint32_t star_rand(void) { rnd = rnd * 1103515245u + 12345u; return rnd >> 8; }

static void star_new(unsigned i, int16_t z)
{
    st_x[i] = (int16_t)((int32_t)(star_rand() & 2047u) - 1024);
    st_y[i] = (int16_t)((int32_t)(star_rand() & 2047u) - 1024);
    st_z[i] = z;
}

void stars_init(void)
{
    unsigned i;
    for (i = STAR_NEAR; i <= STAR_FAR; i++) {
        fx[i] = (int16_t)((102400u + i / 2u) / i);
        fy[i] = (int16_t)((95573u + i / 2u) / i);
    }
    for (i = 0; i < STARS; i++) star_new(i, (int16_t)(STAR_NEAR + (int16_t)(star_rand() % 977u)));
}

void stars_step(unsigned frames, uint16_t *sat, unsigned first, void (*poll)(void))
{
    int16_t sn, cs;
    unsigned i;
    phase = (uint16_t)(phase - STAR_TURN * frames);
    sn = scene_fsin(phase);
    cs = scene_fsin((uint16_t)(phase + 16384u));
    for (i = 0; i < STARS; i++) {
        uint16_t *s = sat + 4u * (first + i);
        int16_t z, rx, ry, sx, sy;
        if ((i & 7u) == 7u) poll();
        st_z[i] = (int16_t)(st_z[i] - STAR_SPEED * (int16_t)frames);
        if (st_z[i] < STAR_NEAR) star_new(i, STAR_FAR);
        z = st_z[i];
        rx = (int16_t)(((int32_t)st_x[i] * cs - (int32_t)st_y[i] * sn) >> 14);
        ry = (int16_t)(((int32_t)st_x[i] * sn + (int32_t)st_y[i] * cs) >> 14);
        sx = (int16_t)(SCR_W / 2 + (((int32_t)rx * fx[z]) >> 10));
        sy = (int16_t)(SCR_H / 2 + (((int32_t)ry * fy[z]) >> 10));
        if (sx < 0 || sx >= SCR_W - 3 || sy < 0 || sy >= SCR_H - 3) {
            star_new(i, STAR_FAR);
            s[0] = 0;               /* above the screen: not shown */
            continue;
        }
        s[0] = (uint16_t)(128 + sy);
        s[2] = (uint16_t)(0x4000u | (STAR_PAT + (z < 300 ? 2u : z < 600 ? 1u : 0u)));
        s[3] = (uint16_t)(128 + sx);
    }
}
