/*
 * flight.h -- the ship's flight and lasers on the 68000 (cart/flight.c).
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#ifndef FLIGHT_H
#define FLIGHT_H

#include <stdint.h>
#include "scene.h"

/* pad bits, 1 = pressed */
#define PAD_UP    0x01u
#define PAD_DOWN  0x02u
#define PAD_LEFT  0x04u
#define PAD_RIGHT 0x08u
#define PAD_B     0x10u
#define PAD_C     0x20u
#define PAD_A     0x40u
#define PAD_START 0x80u

#define CRUISE    (5 << 8)         /* star speed, depth units a frame, Q8 */
#define HYPER     (56 << 8)
#define NBOLT     8

struct flight {
    struct attitude a;
    int32_t x, y, vx, vy;          /* window top left on the screen and its speed, pixels Q8 */
    int32_t speed;                 /* star speed, Q8 */
    unsigned cool;                 /* frames until the guns fire again */
};

/* a laser bolt: start and vanishing point on the screen (pixels) and its distance factor, Q8 (256 at the gun, 0 at the
 * vanishing point) */
struct bolt { int16_t x0, y0, vx, vy, s; };

void flight_init(struct flight *f);

/* one frame of flight with the pad state pad */
void flight_step(struct flight *f, unsigned pad);

/* hyperspace level 0..8 of the star speed */
unsigned flight_hyper(const struct flight *f);

/* one frame of the bolts; with fire, a pair from the guns gun[2] toward the vanishing point vp (screen pixels) when
 * the guns are ready; the result
 * is 1 when a pair left */
int bolts_step(struct flight *f, struct bolt *b, int fire, const int16_t gun[2][2], const int16_t vp[2]);

#endif
