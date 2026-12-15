/*
 * scene.h -- the view of the SVP starship cartridge: the ship seen from behind and above at a given attitude, as the
 * 2 x 3 projection the SSP applies (cart/iram.s).  Compiled into the 68000 program (cart/main.c, cart/ship.c) and into
 * the reference model (tools/tref.c), with the same integer arithmetic on both.
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#ifndef SCENE_H
#define SCENE_H

#include <stdint.h>

#define WIN_W       128            /* window, pixels */
#define WIN_H       96
#define SCENE_NPART 7              /* parts of the model (gen/ship.h NPART) */
#define MBOX_WORDS  (18 + SCENE_NPART)   /* view 8, light 3, view direction 3, wire, shards 3, part order */
#define ROLL_MAX    6554           /* attitude limits, radians Q14: 0.40 */
#define YAW_MAX     1966           /* 0.12 */
#define PITCH_MAX   1966           /* 0.12 */
#define NSCRIPT     512            /* test attitudes: a scripted flight of 512 frames, */
#define NGRID       125            /* then the 5 x 5 x 5 grid of -max, -max / 2, 0, max / 2, max, */
#define NTEST       (NSCRIPT + NGRID + 8 + 64)   /* then 8 wire frames and 64 frames of shards */

/* attitude, radians Q14: roll about the line of flight (positive: right wing up), yaw (positive: nose right), pitch
 * (positive: nose down); each within its limit */
struct attitude { int16_t roll, yaw, pitch; };

extern const int16_t scene_sin[256];   /* round(16384 sin(2 pi i / 256)), Q14 */
/* CRAM image: line 0 backdrop, line 1 the ship, line 2 stars, flames, bolts and shards, line 3 text, enemies, their
 * shots and the life bar */
extern const uint16_t scene_cram[64];

/* Mailbox of the ship at attitude a: wire (not 0: its edges only), or shards (frames since it broke into shards;
 * 0: whole). */
void scene_frame(const struct attitude *a, int16_t wire, int16_t shards, int16_t mb[MBOX_WORDS]);

/* Test t (0..NTEST - 1): attitude, wire and shards. */
void scene_test(unsigned t, struct attitude *a, int16_t *wire, int16_t *shards);

/* The engine exhausts (0, 1) and the guns (2, 3) of mailbox mb as window pixels (x, row). */
void scene_points(const int16_t mb[MBOX_WORDS], int16_t pt[4][2]);

/* Q14 sine of a phase in 1/65536 turns, linear between the points of scene_sin. */
int16_t scene_fsin(uint16_t phase);

#endif
