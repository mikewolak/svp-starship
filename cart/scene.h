/*
 * scene.h -- the view of the SVP starship cartridge: the ship seen from behind and above, rolling, yawing and pitching
 * a little as it flies, as the 2 x 3 projection the SSP applies (cart/iram.s).  Compiled into the 68000 program
 * (cart/main.c) and into the reference model (tools/tref.c), with the same integer arithmetic on both.
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#ifndef SCENE_H
#define SCENE_H

#include <stdint.h>

#define WIN_W       128            /* window, pixels */
#define WIN_H       96
#define SCENE_NPART 7              /* parts of the model (gen/ship.h NPART) */
#define MBOX_WORDS  (14 + SCENE_NPART)   /* view 8, light 3, view direction 3, part order */
#define NFRAMES     512            /* scene period in frames */

extern const int16_t scene_sin[256];   /* round(16384 sin(2 pi i / 256)), Q14 */
extern const uint16_t scene_cram[64];  /* CRAM image: line 0 backdrop, line 1 the ship, line 2 stars and flames, line 3 text */

/* Mailbox of scene frame f (0..NFRAMES - 1). */
void scene_frame(unsigned f, int16_t mb[MBOX_WORDS]);

/* Where the window of scene frame f is drawn on the screen (left column and top line), and the two engine exhausts of
 * its mailbox mb as window pixels (x, row). */
void scene_place(unsigned f, const int16_t mb[MBOX_WORDS], int16_t *left, int16_t *top, int16_t eng[2][2]);

/* Q14 sine of a phase in 1/65536 turns, linear between the points of scene_sin. */
int16_t scene_fsin(uint16_t phase);

#endif
