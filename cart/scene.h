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
#define SCENE_NPART 7              /* parts of the ship (gen/ship.h NPART) */
#define SCENE_NBPART 15            /* parts of the boss (gen/ship.h NBPART), after the ship's */
#define MBOX_WORDS  44             /* view 8, light 3, view direction 3, wire, shards 3, part count, boss, order 24 */
#define BOSS_W      128            /* the boss's window, pixels */
#define BOSS_H      64
#define BROLL_MAX   1311           /* the boss's attitude limits, radians Q14: 0.08 */
#define BYAW_MAX    5734           /* 0.35 */
#define BPITCH_MAX  983            /* 0.06 */
#define ROLL_MAX    6554           /* attitude limits, radians Q14: 0.40 */
#define YAW_MAX     1966           /* 0.12 */
#define PITCH_MAX   1966           /* 0.12 */
#define NSCRIPT     512            /* test attitudes: a scripted flight of 512 frames, */
#define NGRID       125            /* then the 5 x 5 x 5 grid of -max, -max / 2, 0, max / 2, max, */
#define NTEST_SHIP  (NSCRIPT + NGRID + 8 + 64)   /* then 8 wire frames and 64 frames of shards */
#define NTEST       (NTEST_SHIP + 125 + 8 + 32)   /* then the boss: its grid, 8 wire frames, 32 frames of shards */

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

/* The boss's mailbox at attitude a, wire or shards as for the ship. */
void scene_boss_frame(const struct attitude *a, int16_t wire, int16_t shards, int16_t mb[MBOX_WORDS]);

/* Mailbox words 14..43 for wire or shards and the parts first .. first + n - 1. */
void scene_mailbox_tail(int16_t mb[MBOX_WORDS], int16_t wire, int16_t shards, unsigned first, unsigned n);

/* Words 14..43 of the boss's mailbox. */
void scene_boss_tail(int16_t wire, int16_t shards, int16_t mb[MBOX_WORDS]);

/* Pose i (0..255) of the boss's flight: yaw 13 / 16 of its limit by sin(2 pi i / 256), roll by sin(6 pi i / 256), pitch by
 * sin(4 pi i / 256 + 0.86); its mailbox words 0..13 for each pose are the table of tools/mkposes.c. */
void scene_boss_pose(unsigned i, struct attitude *a);

/* Test t (0..NTEST - 1): attitude, wire and shards. */
void scene_test(unsigned t, struct attitude *a, int16_t *wire, int16_t *shards);

/* Test t (0..NTEST - 1): the ship's mailbox and the boss's (word 19 of the ship's set from NTEST_SHIP on). */
void scene_test_mailboxes(unsigned t, int16_t mb[MBOX_WORDS], int16_t bmb[MBOX_WORDS]);

/* The boss's turret muzzles (0, 1) and core front (2) of its mailbox mb as window pixels (x, row). */
void scene_boss_points(const int16_t mb[MBOX_WORDS], int16_t pt[3][2]);

/* The engine exhausts (0, 1) and the guns (2, 3) of mailbox mb as window pixels (x, row). */
void scene_points(const int16_t mb[MBOX_WORDS], int16_t pt[4][2]);

/* Q14 sine of a phase in 1/65536 turns, linear between the points of scene_sin. */
int16_t scene_fsin(uint16_t phase);

#endif
