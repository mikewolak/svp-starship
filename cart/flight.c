/*
 * flight.c -- the ship's flight and lasers on the 68000 (cart/flight.h).
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Each frame every attitude angle moves 1/8 (yaw 1/16) of the way to its target, a first-order lag that never
 * overshoots, so the attitude stays within the limits of cart/scene.h (the attitudes checked by make check):
 *   roll target  +ROLL_MAX with left, -ROLL_MAX with right (the ship banks toward the side it turns to), else 0;
 *   yaw target   -YAW_MAX with left, +YAW_MAX with right, else 0;
 *   pitch target -PITCH_MAX with up (nose up), +PITCH_MAX with down, else 0.
 * The bank and the pitch accelerate the window: ax = -roll x 30 / 4096, ay = pitch x 25 / 1024 (pixels Q8 a frame
 * squared, 48 at the limits); each speed loses 1/16 a frame, so the top speed is 3 pixels a frame.  The window's top
 * left stays within x 8..184, y 12..112 (the window ends above line 216); at a border its speed in that direction is
 * set to 0.
 * Star speed: with C it moves 1/16 of the way to HYPER a frame, without C 1/16 of the way back to CRUISE.
 * Bolts: with A or B a pair leaves the guns every 6 frames; a bolt's distance factor s falls by 1/16 a frame and the
 * bolt ends below 64 (after 22 frames), so at most 4 pairs fly at once.
 */
#include "flight.h"

#define X_MIN (8 << 8)
#define X_MAX (184 << 8)
#define Y_MIN (12 << 8)
#define Y_MAX (112 << 8)
#define FIRE_GAP 6u

void flight_init(struct flight *f)
{
    f->a.roll = f->a.yaw = f->a.pitch = 0;
    f->x = 96 << 8; f->y = 76 << 8;
    f->vx = f->vy = 0;
    f->speed = CRUISE;
    f->cool = 0;
}

static int16_t ease(int16_t v, int16_t target, unsigned shift)
{
    return (int16_t)(v + ((int16_t)(target - v) >> shift));
}

void flight_step(struct flight *f, unsigned pad)
{
    int16_t tr = 0, ty = 0, tp = 0;
    if (pad & PAD_LEFT) { tr = ROLL_MAX; ty = -YAW_MAX; }
    else if (pad & PAD_RIGHT) { tr = -ROLL_MAX; ty = YAW_MAX; }
    if (pad & PAD_UP) tp = -PITCH_MAX;
    else if (pad & PAD_DOWN) tp = PITCH_MAX;
    f->a.roll = ease(f->a.roll, tr, 3);
    f->a.yaw = ease(f->a.yaw, ty, 4);
    f->a.pitch = ease(f->a.pitch, tp, 3);
    f->vx += ((int32_t)-f->a.roll * 30) >> 12;
    f->vy += ((int32_t)f->a.pitch * 25) >> 10;
    f->vx -= f->vx >> 4;
    f->vy -= f->vy >> 4;
    f->x += f->vx;
    f->y += f->vy;
    if (f->x < X_MIN) { f->x = X_MIN; f->vx = 0; }
    if (f->x > X_MAX) { f->x = X_MAX; f->vx = 0; }
    if (f->y < Y_MIN) { f->y = Y_MIN; f->vy = 0; }
    if (f->y > Y_MAX) { f->y = Y_MAX; f->vy = 0; }
    if (pad & PAD_C) f->speed += (HYPER - f->speed) >> 4;
    else f->speed -= (f->speed - CRUISE) >> 4;
    if (f->cool) f->cool--;
}

unsigned flight_hyper(const struct flight *f)
{
    int32_t h = ((f->speed - CRUISE) * 8 + (HYPER - CRUISE) / 2) / (HYPER - CRUISE);
    return h < 0 ? 0u : h > 8 ? 8u : (unsigned)h;
}

int bolts_step(struct flight *f, struct bolt *b, int fire, const int16_t gun[2][2], const int16_t vp[2])
{
    unsigned i, g = 0;
    for (i = 0; i < NBOLT; i++)
        if (b[i].s) {
            b[i].s = (int16_t)(b[i].s - (b[i].s >> 4));
            if (b[i].s < 64) b[i].s = 0;
        }
    if (!fire || f->cool) return 0;
    for (i = 0; i < NBOLT && g < 2u; i++)
        if (!b[i].s) { b[i].x0 = gun[g][0]; b[i].y0 = gun[g][1]; b[i].vx = vp[0]; b[i].vy = vp[1]; b[i].s = 256; g++; }
    if (g) f->cool = FIRE_GAP;
    return g != 0u;
}
